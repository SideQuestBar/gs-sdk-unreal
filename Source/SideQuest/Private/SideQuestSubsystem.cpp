// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

#include "SideQuestSubsystem.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Base64.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSideQuest, Log, All);

namespace SideQuestPrivate
{
	static const TCHAR* const UserAgent = TEXT("sqb-gs-sdk-unreal/1.1.0");

	/** An unlock is reported like progress: more than any other. */
	static constexpr int64 UnlockProgress = MAX_int64;
	/** How long an achievement the platform refused isn't asked about again. */
	static constexpr double RefusedSeconds = 60.0;
	/** A picture takes longer to send than the rest. */
	static constexpr float UploadSeconds = 60.0f;
	/** How long to wait for a frame to capture: none is drawn while the window is minimised. */
	static constexpr float FrameSeconds = 5.0f;

	static const TCHAR* const NoLeaderboard = TEXT("No leaderboard id given, and this launch option has none (SIDEQUEST_LEADERBOARD).");

	static const TCHAR* PeriodName(ESideQuestPeriod Period)
	{
		switch (Period)
		{
		case ESideQuestPeriod::Day: return TEXT("day");
		case ESideQuestPeriod::Month: return TEXT("month");
		case ESideQuestPeriod::Year: return TEXT("year");
		case ESideQuestPeriod::All: return TEXT("all");
		default: return TEXT("");
		}
	}

	static const ESideQuestPeriod Periods[] = { ESideQuestPeriod::Day, ESideQuestPeriod::Month, ESideQuestPeriod::Year, ESideQuestPeriod::All };

	static bool ParsePeriod(const FString& Name, ESideQuestPeriod& OutPeriod)
	{
		for (const ESideQuestPeriod Period : Periods)
		{
			if (Name == PeriodName(Period))
			{
				OutPeriod = Period;
				return true;
			}
		}
		return false;
	}

	static FString Text(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		FString Value;
		if (Json.IsValid())
		{
			Json->TryGetStringField(Field, Value);
		}
		return Value;
	}

	static double Number(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, bool* bOutFound = nullptr)
	{
		double Value = 0.0;
		const bool bFound = Json.IsValid() && Json->TryGetNumberField(Field, Value);
		if (bOutFound)
		{
			*bOutFound = bFound;
		}
		return bFound ? Value : 0.0;
	}

	static bool Flag(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		bool bValue = false;
		return Json.IsValid() && Json->TryGetBoolField(Field, bValue) && bValue;
	}

	static TSharedPtr<FJsonObject> Object(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		const TSharedPtr<FJsonObject>* Value = nullptr;
		if (Json.IsValid() && Json->TryGetObjectField(Field, Value) && Value)
		{
			return *Value;
		}
		return nullptr;
	}

	static FDateTime Date(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		FDateTime Value(0);
		const FString Iso = Text(Json, Field);
		if (!Iso.IsEmpty())
		{
			FDateTime::ParseIso8601(*Iso, Value);
		}
		return Value;
	}

	static TArray<ESideQuestPeriod> PeriodList(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		TArray<ESideQuestPeriod> Result;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Json.IsValid() && Json->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				FString Name;
				ESideQuestPeriod Period = ESideQuestPeriod::All;
				if (Value.IsValid() && Value->TryGetString(Name) && ParsePeriod(Name, Period))
				{
					Result.Add(Period);
				}
			}
		}
		return Result;
	}

	/** The objects of an array; anything else in it is left out. */
	static TArray<TSharedPtr<FJsonObject>> Objects(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		TArray<TSharedPtr<FJsonObject>> Result;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Json.IsValid() && Json->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				if (Value.IsValid() && Value->Type == EJson::Object)
				{
					Result.Add(Value->AsObject());
				}
			}
		}
		return Result;
	}

	static bool ParseObject(const FString& Source, TSharedPtr<FJsonObject>& OutJson)
	{
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Source);
		return FJsonSerializer::Deserialize(Reader, OutJson) && OutJson.IsValid();
	}

	static FString WriteObject(const TSharedRef<FJsonObject>& Json)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Json, Writer);
		return Out;
	}

	// The engine reads and writes objects and arrays. As the field of an object,
	// a value can be any JSON.

	/** Null when Source isn't JSON. */
	static TSharedPtr<FJsonValue> ParseValue(const FString& Source)
	{
		TSharedPtr<FJsonObject> Holder;
		return ParseObject(TEXT("{\"v\":") + Source + TEXT("}"), Holder) ? Holder->TryGetField(TEXT("v")) : nullptr;
	}

	/** A field as JSON, or empty when it is null or missing. */
	static FString WriteField(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		const TSharedPtr<FJsonValue> Value = Json.IsValid() ? Json->TryGetField(Field) : nullptr;
		if (!Value.IsValid() || Value->IsNull())
		{
			return FString();
		}
		const TSharedRef<FJsonObject> Holder = MakeShared<FJsonObject>();
		Holder->SetField(TEXT("v"), Value);
		return WriteObject(Holder).RightChop(5).LeftChop(1); // {"v":...}
	}

	static TArray<uint8> Utf8(const FString& Source)
	{
		const FTCHARToUTF8 Converted(*Source);
		return TArray<uint8>(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
	}

	/** What the token says about who it is for, or null. Whether it is valid is for the platform to say. */
	static TSharedPtr<FJsonObject> ReadClaims(const FString& Token)
	{
		TSharedPtr<FJsonObject> Claims;
		TArray<FString> Parts;
		if (Token.ParseIntoArray(Parts, TEXT("."), false) == 3)
		{
			// Base64 in its form for URLs, which leaves the padding out.
			FString Payload = Parts[1].Replace(TEXT("-"), TEXT("+")).Replace(TEXT("_"), TEXT("/"));
			while (Payload.Len() % 4 != 0)
			{
				Payload += TEXT("=");
			}
			TArray<uint8> Bytes;
			if (FBase64::Decode(Payload, Bytes))
			{
				Bytes.Add(0);
				ParseObject(FString(UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()))), Claims);
			}
		}
		return Claims;
	}

	static FSideQuestLeaderboard ToLeaderboard(const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestLeaderboard Board;
		Board.Id = Text(Json, TEXT("id"));
		Board.Name = Text(Json, TEXT("name"));
		Board.Description = Text(Json, TEXT("description"));
		Board.bHighestWins = Text(Json, TEXT("order")) != TEXT("asc");
		Board.bIsTime = Text(Json, TEXT("format")) == TEXT("time");
		Board.Decimals = static_cast<int32>(Number(Json, TEXT("decimals")));
		Board.Unit = Text(Json, TEXT("unit"));
		Board.Periods = PeriodList(Json, TEXT("periods"));
		Board.MinScore = Number(Json, TEXT("minScore"), &Board.bHasMinScore);
		Board.MaxScore = Number(Json, TEXT("maxScore"), &Board.bHasMaxScore);
		return Board;
	}

	static FSideQuestLeaderboardEntry ToEntry(const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestLeaderboardEntry Entry;
		Entry.Rank = static_cast<int32>(Number(Json, TEXT("rank")));
		Entry.PlayerId = Text(Json, TEXT("playerId"));
		Entry.Name = Text(Json, TEXT("name"));
		Entry.Score = Number(Json, TEXT("score"));
		Entry.AchievedAt = Date(Json, TEXT("achievedAt"));
		Entry.Detail = Text(Json, TEXT("detail"));
		Entry.MetadataJson = WriteField(Json, TEXT("metadata"));
		Entry.bIsMe = Flag(Json, TEXT("me"));
		return Entry;
	}

	static FSideQuestAchievementResult ToAchievementResult(const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestAchievementResult Result;
		Result.bStored = Flag(Json, TEXT("stored"));
		Result.bUnlocked = Flag(Json, TEXT("unlocked"));
		Result.bNewlyUnlocked = Flag(Json, TEXT("newlyUnlocked"));
		Result.UnlockedAt = Date(Json, TEXT("unlockedAt"));
		Result.Progress = static_cast<int32>(Number(Json, TEXT("progress")));
		Result.Goal = static_cast<int32>(Number(Json, TEXT("goal")));
		return Result;
	}

	/** The digits after the point, point included: ".045", or nothing without decimals. */
	static FString Fraction(int64 Digits, int32 Decimals)
	{
		if (Decimals == 0)
		{
			return FString();
		}
		FString Result = FString::Printf(TEXT("%lld"), Digits);
		while (Result.Len() < Decimals)
		{
			Result.InsertAt(0, TEXT('0'));
		}
		return TEXT(".") + Result;
	}

	static FString SniffContentType(const TArray<uint8>& Bytes)
	{
		if (Bytes.Num() >= 12)
		{
			if (Bytes[0] == 0xFF && Bytes[1] == 0xD8 && Bytes[2] == 0xFF)
			{
				return TEXT("image/jpeg");
			}
			if (Bytes[0] == 0x89 && Bytes[1] == 0x50 && Bytes[2] == 0x4E && Bytes[3] == 0x47)
			{
				return TEXT("image/png");
			}
			if (Bytes[0] == 0x52 && Bytes[1] == 0x49 && Bytes[2] == 0x46 && Bytes[3] == 0x46 && Bytes[8] == 0x57 && Bytes[9] == 0x45)
			{
				return TEXT("image/webp");
			}
		}
		return TEXT("application/octet-stream");
	}
}

struct USideQuestSubsystem::FPendingRequest
{
	FString Verb;
	FString Path;
	FString Url;
	FString Authorization;
	TArray<uint8> Body;
	FString ContentType;
	float Timeout = 0.0f;
	int32 MaxRetries = 0;
	int32 Attempts = 0;
	bool bAnswered = false;
	FOnJson OnDone;
};

struct USideQuestSubsystem::FAchievementState
{
	struct FRefusal
	{
		FSideQuestError Error;
		double At = 0.0;
	};

	struct FWaiting
	{
		FOnAchievement OnDone;
		bool bNotify = true;
	};

	/** The platform's last answer, for calls that ask for no more. */
	TOptional<FSideQuestAchievementResult> Known;
	/** What it last refused. */
	FRefusal UnlockRefusal;
	FRefusal ProgressRefusal;

	/** Whether a request is on its way, and what it reports. */
	bool bSending = false;
	int64 Progress = 0;
	/** The other calls it answers. */
	TArray<FOnAchievement> Sharing;
	/** The calls made since then that ask for more, and the most any of them asks for. */
	TArray<FWaiting> Waiting;
	int64 Highest = 0;
};

USideQuestSubsystem* USideQuestSubsystem::Get(const UObject* WorldContextObject)
{
	const UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(WorldContextObject);
	return GameInstance ? GameInstance->GetSubsystem<USideQuestSubsystem>() : nullptr;
}

void USideQuestSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FSideQuestSettings Settings;
	Settings.ApiUrl = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_API_URL"));
	Settings.Token = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_TOKEN"));
	Settings.PlayerName = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_USERNAME"));
	Settings.PlayerId = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_PLAYER_ID"));
	Settings.GameId = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_GAME_ID"));
	Settings.LaunchOption = FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_LAUNCH_OPTION")));
	Settings.LeaderboardId = FPlatformMisc::GetEnvironmentVariable(TEXT("SIDEQUEST_LEADERBOARD"));
	Configure(Settings);

	// Screenshots are encoded on a worker thread, where modules can't be loaded.
	FModuleManager::Get().LoadModule(TEXT("ImageWrapper"));
}

void USideQuestSubsystem::Deinitialize()
{
	// What is on its way still arrives, but there is nobody left to tell.
	bOver = true;
	StopWaitingForScreenshot();
	ScreenshotDone = nullptr;
	Achievements.Reset();
	Super::Deinitialize();
}

void USideQuestSubsystem::Configure(const FSideQuestSettings& Settings)
{
	ApiUrl = Settings.ApiUrl;
	while (ApiUrl.EndsWith(TEXT("/")))
	{
		ApiUrl.LeftChopInline(1);
	}
	Token = Settings.Token;
	PlayerName = Settings.PlayerName;
	PlayerId = Settings.PlayerId;
	GameId = Settings.GameId;
	LaunchOption = Settings.LaunchOption;
	LeaderboardId = Settings.LeaderboardId;
	Achievements.Reset();

	// A test token comes without the player's id, but says who it is for.
	const TSharedPtr<FJsonObject> Claims = SideQuestPrivate::ReadClaims(Token);
	if (PlayerName.IsEmpty())
	{
		PlayerName = SideQuestPrivate::Text(Claims, TEXT("name"));
	}
	if (PlayerId.IsEmpty())
	{
		PlayerId = SideQuestPrivate::Text(Claims, TEXT("sub"));
	}
	if (GameId.IsEmpty())
	{
		GameId = SideQuestPrivate::Text(Claims, TEXT("game"));
	}
}

FString USideQuestSubsystem::FormatScore(double Score, const FSideQuestLeaderboard& Leaderboard)
{
	static constexpr int64 Scales[] = { 1, 10, 100, 1000 };
	const int32 Decimals = FMath::Clamp(Leaderboard.Decimals, 0, 3);
	const int64 Scale = Scales[Decimals];
	const TCHAR* const Sign = Score < 0.0 ? TEXT("-") : TEXT("");
	// No score is larger than this one.
	const double Size = FMath::Min(FMath::Abs(Score), 9007199254740991.0);

	if (Leaderboard.bIsTime)
	{
		// Truncated, like a stopwatch: 59.9996 s never shows as 1:00.000.
		const int64 Units = static_cast<int64>(Size / static_cast<double>(1000 / Scale));
		const int64 Total = Units / Scale;
		const int64 Hours = Total / 3600;
		const int32 Minutes = static_cast<int32>(Total / 60 % 60);
		const int32 Seconds = static_cast<int32>(Total % 60);
		const FString Clock = Hours > 0
			? FString::Printf(TEXT("%lld:%02d:%02d"), Hours, Minutes, Seconds)
			: FString::Printf(TEXT("%d:%02d"), Minutes, Seconds);
		return Sign + Clock + SideQuestPrivate::Fraction(Units % Scale, Decimals);
	}

	const int64 Whole = static_cast<int64>(Size);
	const double Rest = (Size - static_cast<double>(Whole)) * static_cast<double>(Scale);
	int64 Units = Whole * Scale + static_cast<int64>(Rest);
	// Halves go up, like on the website, by the digits a score is written with:
	// the double nearest to 1.005 is a hair less. This division gives that same
	// double, as long as its numbers are exact.
	const bool bUp = Units < (int64(1) << 51)
		? Size >= (2.0 * static_cast<double>(Units) + 1.0) / (2.0 * static_cast<double>(Scale))
		: FMath::Frac(Rest) >= 0.5;
	if (bUp)
	{
		++Units;
	}

	FString Number = FString::Printf(TEXT("%lld"), Units / Scale);
	for (int32 Index = Number.Len() - 3; Index > 0; Index -= 3)
	{
		Number.InsertAt(Index, TEXT(','));
	}
	Number = Sign + Number + SideQuestPrivate::Fraction(Units % Scale, Decimals);
	const FString Unit = Leaderboard.Unit.TrimStartAndEnd();
	return Unit.IsEmpty() ? Number : Number + TEXT(" ") + Unit;
}

// --- Calls -------------------------------------------------------------------

void USideQuestSubsystem::GetMe(FOnMe OnDone)
{
	Send(TEXT("GET"), TEXT("/me"), nullptr, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestMe Me;
		if (Error.IsOk())
		{
			const TSharedPtr<FJsonObject> Game = SideQuestPrivate::Object(Json, TEXT("game"));
			const TSharedPtr<FJsonObject> Player = SideQuestPrivate::Object(Json, TEXT("player"));
			Me.GameId = SideQuestPrivate::Text(Game, TEXT("id"));
			Me.GameSlug = SideQuestPrivate::Text(Game, TEXT("slug"));
			Me.GameTitle = SideQuestPrivate::Text(Game, TEXT("title"));
			Me.bHasPlayer = Player.IsValid();
			Me.PlayerId = SideQuestPrivate::Text(Player, TEXT("id"));
			Me.PlayerName = SideQuestPrivate::Text(Player, TEXT("name"));
			Me.PlayerSessionEnded = SideQuestPrivate::Text(Json, TEXT("playerSessionEnded"));
			Me.LaunchOption = static_cast<int32>(SideQuestPrivate::Number(Json, TEXT("launchOption")));
			Me.bTestMode = SideQuestPrivate::Flag(Json, TEXT("testMode"));
			Me.ExpiresAt = SideQuestPrivate::Date(Json, TEXT("expiresAt"));
		}
		if (OnDone)
		{
			OnDone(Error, Me);
		}
	});
}

void USideQuestSubsystem::GetLeaderboards(FOnLeaderboards OnDone)
{
	Send(TEXT("GET"), TEXT("/leaderboards"), nullptr, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		TArray<FSideQuestLeaderboard> Boards;
		for (const TSharedPtr<FJsonObject>& Item : SideQuestPrivate::Objects(Json, TEXT("leaderboards")))
		{
			Boards.Add(SideQuestPrivate::ToLeaderboard(Item));
		}
		if (OnDone)
		{
			OnDone(Error, Boards);
		}
	});
}

void USideQuestSubsystem::GetLeaderboard(FOnLeaderboard OnDone, ESideQuestPeriod Period, int32 Limit, int32 Offset, const FString& InLeaderboardId, const FString& Key)
{
	const FString Id = ResolveLeaderboard(InLeaderboardId);
	if (Id.IsEmpty())
	{
		const FSideQuestError Error = Fail(TEXT("no_leaderboard"), SideQuestPrivate::NoLeaderboard);
		if (OnDone)
		{
			OnDone(Error, FSideQuestLeaderboardPage());
		}
		return;
	}

	FString Path = FString::Printf(TEXT("/leaderboards/%s?limit=%d"), *FGenericPlatformHttp::UrlEncode(Id), Limit);
	if (Period != ESideQuestPeriod::LeaderboardDefault)
	{
		Path += FString::Printf(TEXT("&period=%s"), SideQuestPrivate::PeriodName(Period));
	}
	if (!Key.IsEmpty())
	{
		Path += TEXT("&key=") + FGenericPlatformHttp::UrlEncode(Key);
	}
	if (Offset > 0)
	{
		Path += FString::Printf(TEXT("&offset=%d"), Offset);
	}

	Send(TEXT("GET"), Path, nullptr, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestLeaderboardPage Page;
		if (Error.IsOk())
		{
			Page.Leaderboard = SideQuestPrivate::ToLeaderboard(SideQuestPrivate::Object(Json, TEXT("leaderboard")));
			SideQuestPrivate::ParsePeriod(SideQuestPrivate::Text(Json, TEXT("period")), Page.Period);
			Page.PeriodKey = SideQuestPrivate::Text(Json, TEXT("periodKey"));
			Page.Total = static_cast<int32>(SideQuestPrivate::Number(Json, TEXT("total")));
			for (const TSharedPtr<FJsonObject>& Item : SideQuestPrivate::Objects(Json, TEXT("entries")))
			{
				Page.Entries.Add(SideQuestPrivate::ToEntry(Item));
			}
			const TSharedPtr<FJsonObject> Me = SideQuestPrivate::Object(Json, TEXT("me"));
			Page.bHasMe = Me.IsValid();
			if (Me.IsValid())
			{
				Page.Me = SideQuestPrivate::ToEntry(Me);
			}
		}
		if (OnDone)
		{
			OnDone(Error, Page);
		}
	});
}

void USideQuestSubsystem::SubmitScore(double Score, FOnScore OnDone, const FString& MetadataJson, const FString& InLeaderboardId, const FString& Detail)
{
	const FString Id = ResolveLeaderboard(InLeaderboardId);
	const TSharedPtr<FJsonValue> Metadata = MetadataJson.IsEmpty() ? nullptr : SideQuestPrivate::ParseValue(MetadataJson);
	FSideQuestError Refused;
	if (Id.IsEmpty())
	{
		Refused = Fail(TEXT("no_leaderboard"), SideQuestPrivate::NoLeaderboard);
	}
	else if (!FMath::IsFinite(Score))
	{
		Refused = Fail(TEXT("score_refused"), TEXT("The score must be a finite number."));
	}
	else if (!MetadataJson.IsEmpty() && !Metadata.IsValid())
	{
		Refused = Fail(TEXT("score_refused"), TEXT("metadata must be JSON."));
	}
	if (!Refused.IsOk())
	{
		if (OnDone)
		{
			OnDone(Refused, FSideQuestScoreResult());
		}
		return;
	}

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("score"), Score);
	if (Metadata.IsValid())
	{
		Body->SetField(TEXT("metadata"), Metadata);
	}
	if (!Detail.IsEmpty())
	{
		Body->SetStringField(TEXT("detail"), Detail);
	}
	const FString Path = FString::Printf(TEXT("/leaderboards/%s/scores"), *FGenericPlatformHttp::UrlEncode(Id));
	Send(TEXT("POST"), Path, Body, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestScoreResult Result;
		if (Error.IsOk())
		{
			Result.bStored = SideQuestPrivate::Flag(Json, TEXT("stored"));
			Result.Score = SideQuestPrivate::Number(Json, TEXT("score"));
			Result.Improved = SideQuestPrivate::PeriodList(Json, TEXT("improved"));
			const TSharedPtr<FJsonObject> Best = SideQuestPrivate::Object(Json, TEXT("best"));
			const TSharedPtr<FJsonObject> Rank = SideQuestPrivate::Object(Json, TEXT("rank"));
			for (const ESideQuestPeriod Period : SideQuestPrivate::Periods)
			{
				bool bFound = false;
				const double BestScore = SideQuestPrivate::Number(Best, SideQuestPrivate::PeriodName(Period), &bFound);
				if (bFound)
				{
					Result.Best.Add(Period, BestScore);
				}
				const double Place = SideQuestPrivate::Number(Rank, SideQuestPrivate::PeriodName(Period), &bFound);
				if (bFound)
				{
					Result.Rank.Add(Period, static_cast<int32>(Place));
				}
			}
		}
		if (OnDone)
		{
			OnDone(Error, Result);
		}
	});
}

void USideQuestSubsystem::GetAchievements(FOnAchievements OnDone)
{
	Send(TEXT("GET"), TEXT("/achievements"), nullptr, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		TArray<FSideQuestAchievement> List;
		for (const TSharedPtr<FJsonObject>& Item : SideQuestPrivate::Objects(Json, TEXT("achievements")))
		{
			FSideQuestAchievement& Achievement = List.AddDefaulted_GetRef();
			Achievement.Id = SideQuestPrivate::Text(Item, TEXT("id"));
			Achievement.Name = SideQuestPrivate::Text(Item, TEXT("name"));
			Achievement.Description = SideQuestPrivate::Text(Item, TEXT("description"));
			Achievement.bHidden = SideQuestPrivate::Flag(Item, TEXT("hidden"));
			Achievement.Goal = static_cast<int32>(SideQuestPrivate::Number(Item, TEXT("goal")));
			Achievement.IconUrl = SideQuestPrivate::Text(Item, TEXT("icon"));
			Achievement.bUnlocked = SideQuestPrivate::Flag(Item, TEXT("unlocked"));
			Achievement.UnlockedAt = SideQuestPrivate::Date(Item, TEXT("unlockedAt"));
			Achievement.Progress = static_cast<int32>(SideQuestPrivate::Number(Item, TEXT("progress")));
		}
		if (OnDone)
		{
			OnDone(Error, List);
		}
	});
}

void USideQuestSubsystem::UnlockAchievement(const FString& AchievementId, FOnAchievement OnDone, bool bNotify)
{
	Report(AchievementId, SideQuestPrivate::UnlockProgress, bNotify, MoveTemp(OnDone));
}

void USideQuestSubsystem::SetAchievementProgress(const FString& AchievementId, int32 Progress, FOnAchievement OnDone, bool bNotify)
{
	if (Progress < 0)
	{
		const FSideQuestError Error = Fail(TEXT("bad_request"), TEXT("progress must be 0 or more."));
		if (OnDone)
		{
			OnDone(Error, FSideQuestAchievementResult());
		}
		return;
	}
	Report(AchievementId, Progress, bNotify, MoveTemp(OnDone));
}

// There is never more than one request per achievement on its way. Calls that
// ask for no more than it does share its answer; the others wait for it, and
// then go out as one, with the highest progress.
void USideQuestSubsystem::Report(const FString& AchievementId, int64 Progress, bool bNotify, FOnAchievement OnDone)
{
	if (!IsAvailable())
	{
		if (OnDone)
		{
			OnDone(Fail(TEXT("unavailable"), FString()), FSideQuestAchievementResult());
		}
		return;
	}

	TSharedPtr<FAchievementState>& Slot = Achievements.FindOrAdd(AchievementId);
	if (!Slot.IsValid())
	{
		Slot = MakeShared<FAchievementState>();
	}
	// Outlives a callback that calls Configure.
	const TSharedRef<FAchievementState> State = Slot.ToSharedRef();

	if (State->Known.IsSet() && (State->Known->bUnlocked || Progress <= State->Known->Progress))
	{
		if (OnDone)
		{
			OnDone(FSideQuestError(), State->Known.GetValue());
		}
		return;
	}
	const FAchievementState::FRefusal& Refusal = Progress == SideQuestPrivate::UnlockProgress ? State->UnlockRefusal : State->ProgressRefusal;
	if (!Refusal.Error.IsOk() && FPlatformTime::Seconds() - Refusal.At < SideQuestPrivate::RefusedSeconds)
	{
		if (OnDone)
		{
			OnDone(Refusal.Error, FSideQuestAchievementResult());
		}
		return;
	}

	if (!State->bSending)
	{
		SendReport(State, AchievementId, Progress, bNotify, MoveTemp(OnDone));
	}
	else if (Progress <= State->Progress)
	{
		if (OnDone)
		{
			State->Sharing.Add(MoveTemp(OnDone));
		}
	}
	else
	{
		State->Highest = FMath::Max(State->Highest, Progress);
		// The first one is there to be sent, the others for their answer.
		if (OnDone || State->Waiting.Num() == 0)
		{
			State->Waiting.Add({ MoveTemp(OnDone), bNotify });
		}
	}
}

void USideQuestSubsystem::SendReport(const TSharedRef<FAchievementState>& State, const FString& AchievementId, int64 Progress, bool bNotify, FOnAchievement OnDone)
{
	const bool bUnlock = Progress == SideQuestPrivate::UnlockProgress;
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	if (!bUnlock)
	{
		Body->SetNumberField(TEXT("progress"), static_cast<double>(Progress));
	}
	if (!bNotify)
	{
		Body->SetBoolField(TEXT("notify"), false);
	}

	State->bSending = true;
	State->Progress = Progress;
	State->Highest = 0;
	const FString Path = FString::Printf(TEXT("/achievements/%s/%s"), *FGenericPlatformHttp::UrlEncode(AchievementId), bUnlock ? TEXT("unlock") : TEXT("progress"));
	Send(TEXT("POST"), Path, Body, [this, State, AchievementId, bUnlock, OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		State->bSending = false;
		const TArray<FOnAchievement> Sharing = MoveTemp(State->Sharing);
		TArray<FAchievementState::FWaiting> Waiting = MoveTemp(State->Waiting);
		const int64 Highest = State->Highest;

		FSideQuestAchievementResult Result;
		if (Error.IsOk())
		{
			Result = SideQuestPrivate::ToAchievementResult(Json);
			State->Known = Result;
			State->Known->bNewlyUnlocked = false;
			if (Result.bNewlyUnlocked)
			{
				OnAchievementUnlocked.Broadcast(AchievementId, Result);
			}
		}
		else if (Error.Status >= 400 && Error.Status < 500 && !Error.Code.StartsWith(TEXT("http_")))
		{
			// The API's own refusal, not a proxy's: asking again would change nothing.
			FAchievementState::FRefusal& Refusal = bUnlock ? State->UnlockRefusal : State->ProgressRefusal;
			Refusal.Error = Error;
			Refusal.At = FPlatformTime::Seconds();
		}

		if (OnDone)
		{
			OnDone(Error, Result);
		}
		// It is newly unlocked for one call only.
		Result.bNewlyUnlocked = false;
		for (const FOnAchievement& Shared : Sharing)
		{
			Shared(Error, Result);
		}
		for (FAchievementState::FWaiting& Next : Waiting)
		{
			Report(AchievementId, Highest, Next.bNotify, MoveTemp(Next.OnDone));
		}
	});
}

// --- Screenshots -------------------------------------------------------------

void USideQuestSubsystem::TakeScreenshot(FOnScreenshot OnDone, int32 Quality, bool bShowUI)
{
	FSideQuestError Error;
	if (!IsAvailable())
	{
		Error = Fail(TEXT("unavailable"), FString());
	}
	else if (bScreenshotPending)
	{
		Error = Fail(TEXT("busy"), TEXT("A screenshot is already being taken."));
	}
	else if (!GEngine || !GEngine->GameViewport)
	{
		Error = Fail(TEXT("not_an_image"), TEXT("There is no game viewport to capture."));
	}
	else if (GEngine->GameViewport->Viewport && GEngine->GameViewport->Viewport->GetSceneHDREnabled())
	{
		// The engine would write the picture to a file instead of handing it over.
		Error = Fail(TEXT("not_an_image"), TEXT("An HDR display output can't be captured."));
	}
	if (!Error.IsOk())
	{
		if (OnDone)
		{
			OnDone(Error, FSideQuestScreenshotResult());
		}
		return;
	}

	bScreenshotPending = true;
	ScreenshotQuality = FMath::Clamp(Quality, 1, 100);
	ScreenshotDone = MoveTemp(OnDone);
	// While this is bound the engine hands the frame over instead of writing a
	// file, for every screenshot: it is unbound as soon as ours arrives.
	ScreenshotCapturedHandle = UGameViewportClient::OnScreenshotCaptured().AddUObject(this, &USideQuestSubsystem::HandleScreenshotCaptured);
	ScreenshotProcessedHandle = FScreenshotRequest::OnScreenshotRequestProcessed().AddUObject(this, &USideQuestSubsystem::HandleScreenshotProcessed);
	FScreenshotRequest::RequestScreenshot(bShowUI);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Waiting = ScreenshotCapturedHandle](float)
	{
		if (ScreenshotCapturedHandle == Waiting)
		{
			FScreenshotRequest::Reset();
			HandleScreenshotProcessed();
		}
		return false;
	}), SideQuestPrivate::FrameSeconds);
}

void USideQuestSubsystem::StopWaitingForScreenshot()
{
	if (ScreenshotCapturedHandle.IsValid())
	{
		UGameViewportClient::OnScreenshotCaptured().Remove(ScreenshotCapturedHandle);
		ScreenshotCapturedHandle.Reset();
	}
	if (ScreenshotProcessedHandle.IsValid())
	{
		FScreenshotRequest::OnScreenshotRequestProcessed().Remove(ScreenshotProcessedHandle);
		ScreenshotProcessedHandle.Reset();
	}
}

void USideQuestSubsystem::HandleScreenshotCaptured(int32 Width, int32 Height, const TArray<FColor>& Bitmap)
{
	StopWaitingForScreenshot();
	if (Width <= 0 || Height <= 0 || Bitmap.Num() != Width * Height)
	{
		FinishScreenshot(Fail(TEXT("not_an_image"), TEXT("The screen could not be captured.")), FSideQuestScreenshotResult());
		return;
	}

	// The bitmap only lives for this call: copy it, then encode off the game thread.
	TWeakObjectPtr<USideQuestSubsystem> WeakThis(this);
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [WeakThis, Pixels = Bitmap, Width, Height, Quality = ScreenshotQuality]()
	{
		TArray64<uint8> Encoded;
		const FImageView Image(Pixels.GetData(), Width, Height, EGammaSpace::sRGB);
		const bool bEncoded = FImageUtils::CompressImage(Encoded, TEXT("jpg"), Image, Quality);
		TArray<uint8> Jpeg;
		if (bEncoded && Encoded.Num() > 0 && Encoded.Num() < MAX_int32)
		{
			Jpeg.Append(Encoded.GetData(), static_cast<int32>(Encoded.Num()));
		}
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Jpeg = MoveTemp(Jpeg)]()
		{
			USideQuestSubsystem* Self = WeakThis.Get();
			if (!Self || Self->bOver)
			{
				return;
			}
			if (Jpeg.Num() == 0)
			{
				Self->FinishScreenshot(Self->Fail(TEXT("not_an_image"), TEXT("The screenshot could not be encoded.")), FSideQuestScreenshotResult());
				return;
			}
			Self->UploadScreenshot(Jpeg, [WeakThis](const FSideQuestError& Error, const FSideQuestScreenshotResult& Result)
			{
				if (USideQuestSubsystem* Owner = WeakThis.Get())
				{
					Owner->FinishScreenshot(Error, Result);
				}
			}, TEXT("image/jpeg"));
		});
	});
}

void USideQuestSubsystem::HandleScreenshotProcessed()
{
	// Runs after every screenshot request. Still waiting means the frame never
	// came (a viewport that can't be read).
	if (ScreenshotCapturedHandle.IsValid())
	{
		StopWaitingForScreenshot();
		FinishScreenshot(Fail(TEXT("not_an_image"), TEXT("The screen could not be captured.")), FSideQuestScreenshotResult());
	}
}

void USideQuestSubsystem::FinishScreenshot(const FSideQuestError& Error, const FSideQuestScreenshotResult& Result)
{
	bScreenshotPending = false;
	const FOnScreenshot Done = MoveTemp(ScreenshotDone);
	ScreenshotDone = nullptr;
	if (Done)
	{
		Done(Error, Result);
	}
}

void USideQuestSubsystem::UploadScreenshot(const TArray<uint8>& ImageBytes, FOnScreenshot OnDone, const FString& ContentType)
{
	if (IsAvailable() && ImageBytes.Num() == 0)
	{
		const FSideQuestError Error = Fail(TEXT("not_an_image"), TEXT("The image is empty."));
		if (OnDone)
		{
			OnDone(Error, FSideQuestScreenshotResult());
		}
		return;
	}
	// Never retried: a second attempt could save the picture twice.
	SendBytes(TEXT("POST"), TEXT("/screenshots"), ImageBytes, ContentType.IsEmpty() ? SideQuestPrivate::SniffContentType(ImageBytes) : ContentType,
		0, FMath::Max(TimeoutSeconds, SideQuestPrivate::UploadSeconds), [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
		{
			FSideQuestScreenshotResult Result;
			if (Error.IsOk())
			{
				Result.bStored = SideQuestPrivate::Flag(Json, TEXT("stored"));
				Result.Id = SideQuestPrivate::Text(Json, TEXT("id"));
				Result.Format = SideQuestPrivate::Text(Json, TEXT("format"));
			}
			if (OnDone)
			{
				OnDone(Error, Result);
			}
		});
}

// --- Transport ---------------------------------------------------------------

FString USideQuestSubsystem::ResolveLeaderboard(const FString& InLeaderboardId) const
{
	return InLeaderboardId.IsEmpty() ? LeaderboardId : InLeaderboardId;
}

FSideQuestError USideQuestSubsystem::Fail(const FString& Code, const FString& Message)
{
	if (!IsAvailable())
	{
		return FSideQuestError(TEXT("unavailable"), TEXT("No SideQuest token: the game was not started by a station."));
	}
	const FSideQuestError Error(Code, Message);
	UE_LOG(LogSideQuest, Warning, TEXT("%s: %s"), *Error.Code, *Error.Message);
	OnRequestFailed.Broadcast(Error);
	return Error;
}

void USideQuestSubsystem::Send(const FString& Verb, const FString& Path, const TSharedPtr<FJsonObject>& Body, FOnJson OnDone)
{
	SendBytes(Verb, Path, Body.IsValid() ? SideQuestPrivate::Utf8(SideQuestPrivate::WriteObject(Body.ToSharedRef())) : TArray<uint8>(),
		TEXT("application/json"), Retries, TimeoutSeconds, MoveTemp(OnDone));
}

void USideQuestSubsystem::SendBytes(const FString& Verb, const FString& Path, TArray<uint8> Body, const FString& ContentType, int32 MaxRetries, float Timeout, FOnJson OnDone)
{
	if (!IsAvailable())
	{
		if (OnDone)
		{
			OnDone(Fail(TEXT("unavailable"), FString()), nullptr);
		}
		return;
	}
	const TSharedRef<FPendingRequest> Pending = MakeShared<FPendingRequest>();
	Pending->Verb = Verb;
	Pending->Path = Path;
	// Where it goes and for whom is settled now, whatever Configure sets until the last attempt.
	Pending->Url = ApiUrl + Path;
	Pending->Authorization = TEXT("Bearer ") + Token;
	Pending->Body = MoveTemp(Body);
	Pending->ContentType = ContentType;
	Pending->Timeout = FMath::Max(1.0f, Timeout);
	Pending->MaxRetries = FMath::Max(0, MaxRetries);
	Pending->OnDone = MoveTemp(OnDone);
	Attempt(Pending);
}

void USideQuestSubsystem::Attempt(const TSharedRef<FPendingRequest>& Pending)
{
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Pending->Url);
	Request->SetVerb(Pending->Verb);
	Request->SetHeader(TEXT("Authorization"), Pending->Authorization);
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("User-Agent"), SideQuestPrivate::UserAgent);
	if (Pending->Body.Num() > 0)
	{
		Request->SetHeader(TEXT("Content-Type"), Pending->ContentType);
		Request->SetContent(Pending->Body);
	}
	Request->SetTimeout(Pending->Timeout);

	const double StartedAt = FPlatformTime::Seconds();
	Pending->bAnswered = false;
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, Pending, StartedAt](FHttpRequestPtr, FHttpResponsePtr Response, bool bSucceeded)
	{
		Pending->bAnswered = true;
		if (bOver)
		{
			return;
		}
		FSideQuestError Error;
		TSharedPtr<FJsonObject> Json;
		const int32 Status = Response.IsValid() ? Response->GetResponseCode() : 0;
		if (!bSucceeded || !Response.IsValid() || Status <= 0)
		{
			Error = FPlatformTime::Seconds() - StartedAt >= Pending->Timeout - 0.05
				? FSideQuestError(TEXT("timeout"), FString::Printf(TEXT("No answer within %g s."), Pending->Timeout))
				: FSideQuestError(TEXT("network"), TEXT("The request failed."));
		}
		else
		{
			const bool bParsed = SideQuestPrivate::ParseObject(Response->GetContentAsString(), Json);
			if (Status >= 200 && Status < 300)
			{
				if (!bParsed)
				{
					Error = FSideQuestError(TEXT("bad_response"), TEXT("The answer was not what the SDK expects."), Status);
				}
			}
			else
			{
				const FString Code = SideQuestPrivate::Text(SideQuestPrivate::Object(Json, TEXT("data")), TEXT("code"));
				FString Message = SideQuestPrivate::Text(Json, TEXT("statusMessage"));
				if (Message.IsEmpty())
				{
					Message = SideQuestPrivate::Text(Json, TEXT("message"));
				}
				Error = FSideQuestError(
					Code.IsEmpty() ? FString::Printf(TEXT("http_%d"), Status) : Code,
					Message.IsEmpty() ? FString::Printf(TEXT("HTTP %d"), Status) : Message,
					Status);
				Json.Reset();
			}
		}

		const bool bTransient = !Error.IsOk() && (Error.Code == TEXT("network") || Error.Code == TEXT("timeout") || Error.Status >= 500);
		if (bTransient && Pending->Attempts < Pending->MaxRetries)
		{
			const float Delay = 0.4f * FMath::Pow(3.0f, static_cast<float>(Pending->Attempts));
			Pending->Attempts++;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Pending](float)
			{
				if (!bOver)
				{
					Attempt(Pending);
				}
				return false;
			}), Delay);
			return;
		}
		Finish(Pending, Error, Json);
	});

	// A request that can't start usually still answers through its delegate.
	if (!Request->ProcessRequest() && !Pending->bAnswered)
	{
		Request->OnProcessRequestComplete().Unbind();
		Finish(Pending, FSideQuestError(TEXT("network"), TEXT("The request could not be sent.")), nullptr);
	}
}

void USideQuestSubsystem::Finish(const TSharedRef<FPendingRequest>& Pending, const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
{
	if (!Error.IsOk())
	{
		UE_LOG(LogSideQuest, Warning, TEXT("%s %s: %s: %s"), *Pending->Verb, *Pending->Path, *Error.Code, *Error.Message);
		OnRequestFailed.Broadcast(Error);
	}
	if (Pending->OnDone)
	{
		Pending->OnDone(Error, Json);
	}
}
