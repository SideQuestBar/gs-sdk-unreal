// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "SideQuestTypes.h"
#include "SideQuestAsyncActions.generated.h"

class USideQuestSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestScoreDelegate, const FSideQuestScoreResult&, Result, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestLeaderboardDelegate, const FSideQuestLeaderboardPage&, Page, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestLeaderboardsDelegate, const TArray<FSideQuestLeaderboard>&, Leaderboards, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestAchievementDelegate, const FSideQuestAchievementResult&, Result, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestAchievementsDelegate, const TArray<FSideQuestAchievement>&, Achievements, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestScreenshotDelegate, const FSideQuestScreenshotResult&, Result, const FSideQuestError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestMeDelegate, const FSideQuestMe&, Me, const FSideQuestError&, Error);

/** What the SideQuest Blueprint nodes share. */
UCLASS(Abstract)
class SIDEQUEST_API USideQuestAsyncAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

protected:
	void Begin(UObject* WorldContextObject);
	/** The subsystem, or null with an "unavailable" error in OutError. */
	USideQuestSubsystem* Subsystem(FSideQuestError& OutError) const;

	TWeakObjectPtr<UObject> WorldContext;
};

/** Submits a score for the signed-in player. */
UCLASS()
class SIDEQUEST_API USideQuestSubmitScore : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/**
	 * Submits a score for the signed-in player. Only their best per ranking is
	 * kept, so send every score. A time is sent in milliseconds.
	 * @param MetadataJson   A JSON object up to 1 KiB, kept with the player's best.
	 * @param LeaderboardId  Default: the launch option's leaderboard.
	 * @param Detail         A short text about the run (the car, the character), shown in parentheses next to the score. Cut to 64 characters.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Submit Score", AdvancedDisplay = "MetadataJson,LeaderboardId,Detail"))
	static USideQuestSubmitScore* SubmitScore(UObject* WorldContextObject, double Score, FString MetadataJson, FString LeaderboardId, FString Detail);

	UPROPERTY(BlueprintAssignable)
	FSideQuestScoreDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestScoreDelegate OnFailure;

	virtual void Activate() override;

private:
	double Score = 0.0;
	FString MetadataJson;
	FString LeaderboardId;
	FString Detail;
};

/** Reads one page of a leaderboard. */
UCLASS()
class SIDEQUEST_API USideQuestGetLeaderboard : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/**
	 * One page of a leaderboard, with the player's own entry.
	 * @param Limit          1 to 100.
	 * @param LeaderboardId  Default: the launch option's leaderboard.
	 * @param Key            An earlier day, month or year: 2026-12-16, 2026-11, 2025.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Get Leaderboard", AdvancedDisplay = "Offset,LeaderboardId,Key"))
	static USideQuestGetLeaderboard* GetLeaderboard(UObject* WorldContextObject, ESideQuestPeriod Period, int32 Limit = 10, int32 Offset = 0, FString LeaderboardId = TEXT(""), FString Key = TEXT(""));

	UPROPERTY(BlueprintAssignable)
	FSideQuestLeaderboardDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestLeaderboardDelegate OnFailure;

	virtual void Activate() override;

private:
	ESideQuestPeriod Period = ESideQuestPeriod::LeaderboardDefault;
	int32 Limit = 10;
	int32 Offset = 0;
	FString LeaderboardId;
	FString Key;
};

/** Lists the game's leaderboards. */
UCLASS()
class SIDEQUEST_API USideQuestGetLeaderboards : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/** Every leaderboard of the game. */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Get Leaderboards"))
	static USideQuestGetLeaderboards* GetLeaderboards(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable)
	FSideQuestLeaderboardsDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestLeaderboardsDelegate OnFailure;

	virtual void Activate() override;
};

/** Unlocks an achievement, or reports progress towards one. */
UCLASS()
class SIDEQUEST_API USideQuestAchievementAction : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/**
	 * Unlocks an achievement for the signed-in player. Call it whenever the
	 * condition is met: once the platform has it, nothing is sent again.
	 * @param bNotify  Untick when the game shows its own "unlocked" message.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Unlock Achievement", AdvancedDisplay = "bNotify"))
	static USideQuestAchievementAction* UnlockAchievement(UObject* WorldContextObject, FString AchievementId, bool bNotify = true);

	/**
	 * Reports progress towards an achievement with a goal: the total so far,
	 * not the increase. Reaching the goal unlocks it.
	 * @param bNotify  Untick when the game shows its own "unlocked" message.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Set Achievement Progress", AdvancedDisplay = "bNotify"))
	static USideQuestAchievementAction* SetAchievementProgress(UObject* WorldContextObject, FString AchievementId, int32 Progress, bool bNotify = true);

	UPROPERTY(BlueprintAssignable)
	FSideQuestAchievementDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestAchievementDelegate OnFailure;

	virtual void Activate() override;

private:
	FString AchievementId;
	int32 Progress = 0;
	bool bIsProgress = false;
	bool bNotify = true;
};

/** Lists the game's achievements. */
UCLASS()
class SIDEQUEST_API USideQuestGetAchievements : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/** The game's achievements with the player's progress, secret ones included. */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Get Achievements"))
	static USideQuestGetAchievements* GetAchievements(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable)
	FSideQuestAchievementsDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestAchievementsDelegate OnFailure;

	virtual void Activate() override;
};

/** Saves what is on screen to the player's gallery. */
UCLASS()
class SIDEQUEST_API USideQuestTakeScreenshot : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/**
	 * Saves what is on screen to the signed-in player's gallery, like a
	 * screenshot taken with the controller's Share button. At most 10 a minute
	 * per player.
	 * @param Quality  JPEG quality, 1 to 100.
	 * @param bShowUI  Whether the UI is in the picture.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Take Screenshot", AdvancedDisplay = "Quality,bShowUI"))
	static USideQuestTakeScreenshot* TakeScreenshot(UObject* WorldContextObject, int32 Quality = 90, bool bShowUI = true);

	UPROPERTY(BlueprintAssignable)
	FSideQuestScreenshotDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestScreenshotDelegate OnFailure;

	virtual void Activate() override;

private:
	int32 Quality = 90;
	bool bShowUI = true;
};

/** Asks the platform who and what the token is for. */
UCLASS()
class SIDEQUEST_API USideQuestGetMe : public USideQuestAsyncAction
{
	GENERATED_BODY()

public:
	/** Who and what the token is for: a quick check that everything is set up. */
	UFUNCTION(BlueprintCallable, Category = "SideQuest", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "SideQuest Get Me"))
	static USideQuestGetMe* GetMe(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable)
	FSideQuestMeDelegate OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FSideQuestMeDelegate OnFailure;

	virtual void Activate() override;
};
