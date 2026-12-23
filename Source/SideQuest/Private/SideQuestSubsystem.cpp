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
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSideQuest, Log, All);

namespace SideQuestPrivate
{
	static const TCHAR* const UserAgent = TEXT("sqb-gs-sdk-unreal/1.0");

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
				ESideQuestPeriod Period;
				if (Value.IsValid() && ParsePeriod(Value->AsString(), Period))
				{
					Result.Add(Period);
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

	static FString WriteObject(const TSharedPtr<FJsonObject>& Json)
	{
		FString Out;
		if (Json.IsValid())
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Json.ToSharedRef(), Writer);
		}
		return Out;
	}

	static TArray<uint8> Utf8(const FString& Source)
	{
		const FTCHARToUTF8 Converted(*Source);
		return TArray<uint8>(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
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
		Entry.MetadataJson = WriteObject(Object(Json, TEXT("metadata")));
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

	static FString Padded(int64 Value, int32 Digits)
	{
		FString Result = FString::Printf(TEXT("%lld"), Value);
		while (Result.Len() < Digits)
		{
			Result.InsertAt(0, TEXT('0'));
		}
		return Result;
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
	TArray<uint8> Body;
	FString ContentType;
	int32 MaxRetries = 0;
	int32 Attempts = 0;
	bool bAnswered = false;
	FOnJson OnDone;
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
	StopWaitingForScreenshot();
	ScreenshotDone = nullptr;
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
	Achieved.Reset();
}

FString USideQuestSubsystem::FormatScore(double Score, const FSideQuestLeaderboard& Leaderboard)
{
	const int32 Decimals = FMath::Clamp(Leaderboard.Decimals, 0, 3);
	if (Leaderboard.bIsTime)
	{
		const double Ms = FMath::Abs(Score);
		// Truncated, like a stopwatch: 59.9996 s never shows as 1:00.000.
		const int64 Units = static_cast<int64>(FMath::FloorToDouble(Ms / FMath::Pow(10.0, 3 - Decimals)));
		const int64 Scale = static_cast<int64>(FMath::Pow(10.0, Decimals));
		const int64 Total = static_cast<int64>(FMath::FloorToDouble(Ms / 1000.0));
		const int32 Hours = static_cast<int32>(Total / 3600);
		const int32 Minutes = static_cast<int32>(Total % 3600 / 60);
		const int32 Seconds = static_cast<int32>(Total % 60);
		FString Result = Score < 0.0 ? TEXT("-") : TEXT("");
		Result += Hours > 0 ? FString::Printf(TEXT("%d:%02d:%02d"), Hours, Minutes, Seconds) : FString::Printf(TEXT("%d:%02d"), Minutes, Seconds);
		if (Decimals > 0)
		{
			Result += TEXT(".") + SideQuestPrivate::Padded(Units % Scale, Decimals);
		}
		return Result;
	}

	const int64 Scale = static_cast<int64>(FMath::Pow(10.0, Decimals));
	const int64 Scaled = static_cast<int64>(FMath::RoundToDouble(FMath::Abs(Score) * static_cast<double>(Scale)));
	const FString Whole = FString::Printf(TEXT("%lld"), Scaled / Scale);
	const FString Fraction = Decimals > 0 ? SideQuestPrivate::Padded(Scaled % Scale, Decimals) : FString();
	FString Grouped;
	for (int32 Index = 0; Index < Whole.Len(); ++Index)
	{
		if (Index > 0 && (Whole.Len() - Index) % 3 == 0)
		{
			Grouped += TEXT(",");
		}
		Grouped.AppendChar(Whole[Index]);
	}
	FString Result = Score < 0.0 ? TEXT("-") + Grouped : Grouped;
	if (!Fraction.IsEmpty())
	{
		Result += TEXT(".") + Fraction;
	}
	const FString Unit = Leaderboard.Unit.TrimStartAndEnd();
	return Unit.IsEmpty() ? Result : Result + TEXT(" ") + Unit;
}

// --- Calls -------------------------------------------------------------------

void USideQuestSubsystem::GetMe(FOnMe OnDone)
{
	Send(TEXT("GET"), TEXT("/me"), {}, FString(), Retries, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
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
	Send(TEXT("GET"), TEXT("/leaderboards"), {}, FString(), Retries, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		TArray<FSideQuestLeaderboard> Boards;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Error.IsOk() && Json->TryGetArrayField(TEXT("leaderboards"), Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				if (Value.IsValid() && Value->Type == EJson::Object)
				{
					Boards.Add(SideQuestPrivate::ToLeaderboard(Value->AsObject()));
				}
			}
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
		if (OnDone)
		{
			OnDone(Fail(TEXT("no_leaderboard"), TEXT("No leaderboard id given, and this launch option has none (SIDEQUEST_LEADERBOARD).")), FSideQuestLeaderboardPage());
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

	Send(TEXT("GET"), Path, {}, FString(), Retries, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestLeaderboardPage Page;
		if (Error.IsOk())
		{
			Page.Leaderboard = SideQuestPrivate::ToLeaderboard(SideQuestPrivate::Object(Json, TEXT("leaderboard")));
			SideQuestPrivate::ParsePeriod(SideQuestPrivate::Text(Json, TEXT("period")), Page.Period);
			Page.PeriodKey = SideQuestPrivate::Text(Json, TEXT("periodKey"));
			Page.Total = static_cast<int32>(SideQuestPrivate::Number(Json, TEXT("total")));
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (Json->TryGetArrayField(TEXT("entries"), Values) && Values)
			{
				for (const TSharedPtr<FJsonValue>& Value : *Values)
				{
					if (Value.IsValid() && Value->Type == EJson::Object)
					{
						Page.Entries.Add(SideQuestPrivate::ToEntry(Value->AsObject()));
					}
				}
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
	const auto Refuse = [this, &OnDone](const TCHAR* Code, const TCHAR* Message)
	{
		const FSideQuestError Error = Fail(Code, Message);
		if (OnDone)
		{
			OnDone(Error, FSideQuestScoreResult());
		}
	};

	const FString Id = ResolveLeaderboard(InLeaderboardId);
	if (Id.IsEmpty())
	{
		Refuse(TEXT("no_leaderboard"), TEXT("No leaderboard id given, and this launch option has none (SIDEQUEST_LEADERBOARD)."));
		return;
	}
	if (!FMath::IsFinite(Score))
	{
		Refuse(TEXT("score_refused"), TEXT("The score must be a finite number."));
		return;
	}

	FString Body = FString::Printf(TEXT("{\"score\":%s"), *FString::SanitizeFloat(Score));
	if (!MetadataJson.IsEmpty())
	{
		TSharedPtr<FJsonObject> Metadata;
		if (!SideQuestPrivate::ParseObject(MetadataJson, Metadata))
		{
			Refuse(TEXT("score_refused"), TEXT("metadata must be a JSON object."));
			return;
		}
		Body += TEXT(",\"metadata\":") + SideQuestPrivate::WriteObject(Metadata);
	}
	if (!Detail.IsEmpty())
	{
		const TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
		Fields->SetStringField(TEXT("detail"), Detail);
		// {"detail":"..."} without its opening brace; its closing one ends the body.
		Body += TEXT(",") + SideQuestPrivate::WriteObject(Fields).RightChop(1);
	}
	else
	{
		Body += TEXT("}");
	}

	const FString Path = FString::Printf(TEXT("/leaderboards/%s/scores"), *FGenericPlatformHttp::UrlEncode(Id));
	Send(TEXT("POST"), Path, SideQuestPrivate::Utf8(Body), TEXT("application/json"), Retries, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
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
	Send(TEXT("GET"), TEXT("/achievements"), {}, FString(), Retries, [OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		TArray<FSideQuestAchievement> Achievements;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Error.IsOk() && Json->TryGetArrayField(TEXT("achievements"), Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				if (!Value.IsValid() || Value->Type != EJson::Object)
				{
					continue;
				}
				const TSharedPtr<FJsonObject> Item = Value->AsObject();
				FSideQuestAchievement& Achievement = Achievements.AddDefaulted_GetRef();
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
		}
		if (OnDone)
		{
			OnDone(Error, Achievements);
		}
	});
}

void USideQuestSubsystem::UnlockAchievement(const FString& AchievementId, FOnAchievement OnDone, bool bNotify)
{
	if (const FSideQuestAchievementResult* Known = Achieved.Find(AchievementId))
	{
		if (Known->bUnlocked)
		{
			FSideQuestAchievementResult Result = *Known;
			Result.bNewlyUnlocked = false;
			if (OnDone)
			{
				OnDone(FSideQuestError(), Result);
			}
			return;
		}
	}
	SendAchievement(AchievementId, TEXT("unlock"), bNotify ? TEXT("{}") : TEXT("{\"notify\":false}"), MoveTemp(OnDone));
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
	if (const FSideQuestAchievementResult* Known = Achieved.Find(AchievementId))
	{
		if (Known->bUnlocked || Progress <= Known->Progress)
		{
			FSideQuestAchievementResult Result = *Known;
			Result.bNewlyUnlocked = false;
			if (OnDone)
			{
				OnDone(FSideQuestError(), Result);
			}
			return;
		}
	}
	const FString Body = FString::Printf(TEXT("{\"progress\":%d%s}"), Progress, bNotify ? TEXT("") : TEXT(",\"notify\":false"));
	SendAchievement(AchievementId, TEXT("progress"), Body, MoveTemp(OnDone));
}

void USideQuestSubsystem::SendAchievement(const FString& AchievementId, const FString& Action, const FString& Body, FOnAchievement OnDone)
{
	const FString Path = FString::Printf(TEXT("/achievements/%s/%s"), *FGenericPlatformHttp::UrlEncode(AchievementId), *Action);
	Send(TEXT("POST"), Path, SideQuestPrivate::Utf8(Body), TEXT("application/json"), Retries, [this, AchievementId, OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
	{
		FSideQuestAchievementResult Result;
		if (Error.IsOk())
		{
			Result = SideQuestPrivate::ToAchievementResult(Json);
			// A test token stores nothing, so there is nothing to remember.
			if (Result.bStored)
			{
				Achieved.Add(AchievementId, Result);
			}
			if (Result.bNewlyUnlocked)
			{
				OnAchievementUnlocked.Broadcast(AchievementId, Result);
			}
		}
		if (OnDone)
		{
			OnDone(Error, Result);
		}
	});
}

// --- Screenshots -------------------------------------------------------------

void USideQuestSubsystem::TakeScreenshot(FOnScreenshot OnDone, int32 Quality, bool bShowUI)
{
	FSideQuestError Error;
	if (!IsAvailable())
	{
		Error = Fail(TEXT("unavailable"), TEXT(""));
	}
	else if (bScreenshotPending)
	{
		Error = Fail(TEXT("busy"), TEXT("A screenshot is already being taken."));
	}
	else if (!GEngine || !GEngine->GameViewport)
	{
		Error = Fail(TEXT("not_an_image"), TEXT("There is no game viewport to capture."));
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
	TArray<FColor> Pixels = Bitmap;
	const int32 Quality = ScreenshotQuality;
	TWeakObjectPtr<USideQuestSubsystem> WeakThis(this);
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [WeakThis, Pixels = MoveTemp(Pixels), Width, Height, Quality]()
	{
		TArray64<uint8> Encoded;
		const bool bEncoded = FImageUtils::CompressImage(Encoded, TEXT("jpg"), FImageView(Pixels.GetData(), Width, Height), Quality);
		TArray<uint8> Jpeg;
		if (bEncoded && Encoded.Num() > 0 && Encoded.Num() < MAX_int32)
		{
			Jpeg.Append(Encoded.GetData(), static_cast<int32>(Encoded.Num()));
		}
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Jpeg = MoveTemp(Jpeg)]()
		{
			USideQuestSubsystem* Self = WeakThis.Get();
			if (!Self)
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
	// came (an HDR display, a viewport that can't be read).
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
	Send(TEXT("POST"), TEXT("/screenshots"), ImageBytes, ContentType.IsEmpty() ? SideQuestPrivate::SniffContentType(ImageBytes) : ContentType, 0,
		[OnDone = MoveTemp(OnDone)](const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)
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

void USideQuestSubsystem::Send(const FString& Verb, const FString& Path, TArray<uint8> Body, const FString& ContentType, int32 MaxRetries, FOnJson OnDone)
{
	if (!IsAvailable())
	{
		if (OnDone)
		{
			OnDone(Fail(TEXT("unavailable"), TEXT("")), nullptr);
		}
		return;
	}
	const TSharedRef<FPendingRequest> Pending = MakeShared<FPendingRequest>();
	Pending->Verb = Verb;
	Pending->Path = Path;
	Pending->Body = MoveTemp(Body);
	Pending->ContentType = ContentType;
	Pending->MaxRetries = FMath::Max(0, MaxRetries);
	Pending->OnDone = MoveTemp(OnDone);
	Attempt(Pending);
}

void USideQuestSubsystem::Attempt(const TSharedRef<FPendingRequest>& Pending)
{
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(ApiUrl + Pending->Path);
	Request->SetVerb(Pending->Verb);
	Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("User-Agent"), SideQuestPrivate::UserAgent);
	if (Pending->Body.Num() > 0)
	{
		Request->SetHeader(TEXT("Content-Type"), Pending->ContentType);
		Request->SetContent(Pending->Body);
	}
	const float Timeout = FMath::Max(1.0f, TimeoutSeconds);
	Request->SetTimeout(Timeout);

	const double StartedAt = FPlatformTime::Seconds();
	Pending->bAnswered = false;
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, Pending, StartedAt, Timeout](FHttpRequestPtr, FHttpResponsePtr Response, bool bSucceeded)
	{
		Pending->bAnswered = true;
		FSideQuestError Error;
		TSharedPtr<FJsonObject> Json;
		const int32 Status = Response.IsValid() ? Response->GetResponseCode() : 0;
		if (!bSucceeded || !Response.IsValid() || Status <= 0)
		{
			Error = FPlatformTime::Seconds() - StartedAt >= Timeout - 0.05
				? FSideQuestError(TEXT("timeout"), FString::Printf(TEXT("No answer within %g s."), Timeout))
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
				Attempt(Pending);
				return false;
			}), Delay);
			return;
		}
		Finish(Pending, Error, Json);
	});

	// A request that can't start usually still answers through its delegate.
	if (!Request->ProcessRequest() && !Pending->bAnswered)
	{
		Pending->bAnswered = true;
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
