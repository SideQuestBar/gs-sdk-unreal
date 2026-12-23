// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "SideQuestTypes.generated.h"

/** A ranking a leaderboard can keep. */
UENUM(BlueprintType)
enum class ESideQuestPeriod : uint8
{
	/** Only when asking for a leaderboard: its first ranking. */
	LeaderboardDefault UMETA(DisplayName = "Leaderboard's first"),
	Day UMETA(DisplayName = "Today"),
	Month UMETA(DisplayName = "This month"),
	Year UMETA(DisplayName = "This year"),
	All UMETA(DisplayName = "All time"),
};

/**
 * What went wrong, or nothing: Code is empty when the call succeeded.
 *
 * Code is the API's code (score_refused, no_player, not_found, ...) or one of
 * the SDK's own: unavailable (no token: not on a station), network, timeout,
 * bad_response, no_leaderboard, busy, or http_ and the status of an error
 * without a code (a proxy's).
 */
USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestError
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Code;

	/** The same in words, for your logs. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Message;

	/** The HTTP status, or 0 when no answer came. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Status = 0;

	FSideQuestError() = default;
	FSideQuestError(const FString& InCode, const FString& InMessage, int32 InStatus = 0)
		: Code(InCode), Message(InMessage), Status(InStatus)
	{
	}

	bool IsOk() const { return Code.IsEmpty(); }
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestLeaderboard
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Description;

	/** True when the highest score wins; false when the lowest does (a lap time). */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHighestWins = true;

	/** True when scores are times in milliseconds, shown as 1:02.345. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bIsTime = false;

	/** Fraction digits shown: of the number, or of the seconds of a time. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Decimals = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Unit;

	/** The rankings this leaderboard keeps, in order. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	TArray<ESideQuestPeriod> Periods;

	/** Scores outside MinScore..MaxScore are refused, when the leaderboard has them. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHasMinScore = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	double MinScore = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHasMaxScore = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	double MaxScore = 0.0;
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestLeaderboardEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Rank = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString PlayerId;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	double Score = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FDateTime AchievedAt;

	/** The short text shown next to the score; empty when the game sent none. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Detail;

	/** The JSON the game sent with the score; empty when it sent none. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString MetadataJson;

	/** Whether this is the signed-in player's entry. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bIsMe = false;
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestLeaderboardPage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FSideQuestLeaderboard Leaderboard;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	ESideQuestPeriod Period = ESideQuestPeriod::All;

	/** 2026-12-17, 2026-12, 2026 or all. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString PeriodKey;

	/** How many players are ranked. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Total = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	TArray<FSideQuestLeaderboardEntry> Entries;

	/** False for a guest, or when the player has no score in this ranking. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHasMe = false;

	/** The signed-in player's entry wherever it ranks, when bHasMe. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FSideQuestLeaderboardEntry Me;
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestScoreResult
{
	GENERATED_BODY()

	/** False with a test token or in a preview: checked and ranked, not kept. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bStored = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	double Score = 0.0;

	/** The rankings where this score is the player's new best. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	TArray<ESideQuestPeriod> Improved;

	/** The player's best in each ranking, this score included. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	TMap<ESideQuestPeriod, double> Best;

	/** The place of that best in each ranking. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	TMap<ESideQuestPeriod, int32> Rank;

	/** The player's place in a ranking, or 0 when the leaderboard doesn't keep it. */
	int32 RankIn(ESideQuestPeriod Period) const { return Rank.FindRef(Period); }
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestAchievement
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Description;

	/** Secret until unlocked. The game always gets the real name and description. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHidden = false;

	/** The progress that unlocks it, or 0 when it is unlocked directly. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Goal = 0;

	/** URL of its 256 x 256 PNG icon, or empty. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString IconUrl;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bUnlocked = false;

	/** When it was unlocked, if bUnlocked. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FDateTime UnlockedAt;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Progress = 0;
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestAchievementResult
{
	GENERATED_BODY()

	/** False with a test token or in a preview. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bStored = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bUnlocked = false;

	/** Unlocked by this call: true for one call only, however often you make it. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bNewlyUnlocked = false;

	/** When it was unlocked, if bUnlocked. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FDateTime UnlockedAt;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Progress = 0;

	/** The progress that unlocks it, or 0 when it is unlocked directly. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 Goal = 0;
};

USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestScreenshotResult
{
	GENERATED_BODY()

	/** False with a test token or in a preview. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bStored = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Id;

	/** jpg, png or webp. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString Format;
};

/** Who and what the token is for, as the platform sees it. */
USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestMe
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString GameId;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString GameSlug;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString GameTitle;

	/** False for a guest, or once the player signed out. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bHasPlayer = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString PlayerId;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString PlayerName;

	/** Why the token no longer acts for its player, when they signed out. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FString PlayerSessionEnded;

	/** The launch option the game was started with, or 0. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	int32 LaunchOption = 0;

	/** Test tokens and previews: nothing is stored. */
	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	bool bTestMode = false;

	UPROPERTY(BlueprintReadOnly, Category = "SideQuest")
	FDateTime ExpiresAt;
};

/**
 * What Configure sets by hand, in place of the environment. The player and the
 * game's id come from the token when they are left out.
 */
USTRUCT(BlueprintType)
struct SIDEQUEST_API FSideQuestSettings
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString ApiUrl;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString Token;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString PlayerName;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString PlayerId;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString GameId;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	int32 LaunchOption = 0;

	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	FString LeaderboardId;
};
