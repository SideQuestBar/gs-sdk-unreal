// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SideQuestTypes.h"
#include "SideQuestSubsystem.generated.h"

class FJsonObject;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSideQuestAchievementUnlockedEvent, const FString&, AchievementId, const FSideQuestAchievementResult&, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSideQuestRequestFailedEvent, const FSideQuestError&, Error);

/**
 * Leaderboards, achievements, screenshots and the signed-in player on
 * SideQuest game stations.
 *
 * In C++, get it with USideQuestSubsystem::Get(this) and pass a lambda to any
 * call; it runs on the game thread with an FSideQuestError (IsOk() when the
 * call succeeded) and the answer. In Blueprints, use the nodes of the
 * SideQuest category.
 *
 * Away from a station there is no token: IsAvailable() is false and every
 * call answers "unavailable" at once, without a request. No call ever stops
 * the game.
 */
UCLASS()
class SIDEQUEST_API USideQuestSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	using FOnMe = TFunction<void(const FSideQuestError& Error, const FSideQuestMe& Me)>;
	using FOnLeaderboards = TFunction<void(const FSideQuestError& Error, const TArray<FSideQuestLeaderboard>& Leaderboards)>;
	using FOnLeaderboard = TFunction<void(const FSideQuestError& Error, const FSideQuestLeaderboardPage& Page)>;
	using FOnScore = TFunction<void(const FSideQuestError& Error, const FSideQuestScoreResult& Result)>;
	using FOnAchievements = TFunction<void(const FSideQuestError& Error, const TArray<FSideQuestAchievement>& Achievements)>;
	using FOnAchievement = TFunction<void(const FSideQuestError& Error, const FSideQuestAchievementResult& Result)>;
	using FOnScreenshot = TFunction<void(const FSideQuestError& Error, const FSideQuestScreenshotResult& Result)>;

	/** The subsystem of the game instance WorldContextObject belongs to, or null. */
	static USideQuestSubsystem* Get(const UObject* WorldContextObject);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// --- What the station tells the game -------------------------------------

	/** Whether the game has a token: false away from a station. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	bool IsAvailable() const { return !ApiUrl.IsEmpty() && !Token.IsEmpty(); }

	/** Whether a player is signed in on the station (false for a guest). */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	bool HasPlayer() const { return !PlayerId.IsEmpty(); }

	/** The signed-in player's name, or empty for a guest. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	FString GetPlayerName() const { return PlayerName; }

	/** The signed-in player's id, or empty for a guest. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	FString GetPlayerId() const { return PlayerId; }

	/** The game's id (its package folder name). */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	FString GetGameId() const { return GameId; }

	/** The launch option the player picked (1, 2, ...), or 0. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	int32 GetLaunchOption() const { return LaunchOption; }

	/** The id of the leaderboard that launch option shows, or empty. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	FString GetLeaderboardId() const { return LeaderboardId; }

	/**
	 * Sets by hand what the station's environment variables normally provide:
	 * to try a test token in the editor. The player and the game's id come from
	 * the token when they are left out.
	 */
	UFUNCTION(BlueprintCallable, Category = "SideQuest")
	void Configure(const FSideQuestSettings& Settings);

	/** A score as SideQuest shows it: "12,345 pts" for a number, "1:02.345" for a time. */
	UFUNCTION(BlueprintPure, Category = "SideQuest")
	static FString FormatScore(double Score, const FSideQuestLeaderboard& Leaderboard);

	// --- Calls -----------------------------------------------------------------

	/** Who and what the token is for: a quick check that everything is set up. */
	void GetMe(FOnMe OnDone);

	/** Every leaderboard of the game. */
	void GetLeaderboards(FOnLeaderboards OnDone);

	/**
	 * One page of a leaderboard, with the player's own entry.
	 * @param Limit          1 to 100.
	 * @param InLeaderboardId  Default: the launch option's leaderboard.
	 * @param Key            An earlier day, month or year: 2026-12-16, 2026-11, 2025.
	 */
	void GetLeaderboard(
		FOnLeaderboard OnDone,
		ESideQuestPeriod Period = ESideQuestPeriod::LeaderboardDefault,
		int32 Limit = 10,
		int32 Offset = 0,
		const FString& InLeaderboardId = FString(),
		const FString& Key = FString());

	/**
	 * Submits a score for the signed-in player. Only their best per ranking is
	 * kept, so send every score: the answer says where it improved. A time is
	 * sent in milliseconds.
	 * @param MetadataJson     Any JSON up to 1 KiB, kept with the player's best.
	 * @param InLeaderboardId  Default: the launch option's leaderboard.
	 * @param Detail           A short text about the run (the car, the character), shown in
	 *                         parentheses next to the score. Cut to 64 characters.
	 */
	void SubmitScore(
		double Score,
		FOnScore OnDone = nullptr,
		const FString& MetadataJson = FString(),
		const FString& InLeaderboardId = FString(),
		const FString& Detail = FString());

	/** The game's achievements with the player's progress, secret ones included. */
	void GetAchievements(FOnAchievements OnDone);

	/**
	 * Unlocks an achievement for the signed-in player. Call it whenever the
	 * condition is met, every frame if that is simplest: it is sent once, then
	 * answered from memory.
	 * @param bNotify  False when the game shows its own "unlocked" message.
	 */
	void UnlockAchievement(const FString& AchievementId, FOnAchievement OnDone = nullptr, bool bNotify = true);

	/**
	 * Reports progress towards an achievement with a goal: the total so far,
	 * not the increase. Reaching the goal unlocks it. Call it as often as you
	 * like: a value that isn't higher than the last one is answered from memory.
	 */
	void SetAchievementProgress(const FString& AchievementId, int32 Progress, FOnAchievement OnDone = nullptr, bool bNotify = true);

	/**
	 * Saves what is on screen to the signed-in player's gallery, like a
	 * screenshot taken with the controller's Share button. At most 10 a minute
	 * per player. The frame is encoded on a worker thread.
	 * @param Quality  JPEG quality, 1 to 100.
	 * @param bShowUI  Whether the UI (UMG, Slate) is in the picture.
	 */
	void TakeScreenshot(FOnScreenshot OnDone = nullptr, int32 Quality = 90, bool bShowUI = true);

	/** Saves an encoded PNG, JPEG or WebP (up to 16 MiB) to the player's gallery. */
	void UploadScreenshot(const TArray<uint8>& ImageBytes, FOnScreenshot OnDone = nullptr, const FString& ContentType = FString());

	// --- Events and settings -------------------------------------------------

	/** An achievement was unlocked by a call of this game, just now. */
	UPROPERTY(BlueprintAssignable, Category = "SideQuest")
	FSideQuestAchievementUnlockedEvent OnAchievementUnlocked;

	/** A call failed, for any reason but "unavailable": a place to log. */
	UPROPERTY(BlueprintAssignable, Category = "SideQuest")
	FSideQuestRequestFailedEvent OnRequestFailed;

	/** Seconds before an attempt is given up. A screenshot has a minute. */
	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	float TimeoutSeconds = 10.0f;

	/** Extra attempts after a network error, a timeout or a 5xx answer. */
	UPROPERTY(BlueprintReadWrite, Category = "SideQuest")
	int32 Retries = 2;

private:
	struct FPendingRequest;
	struct FAchievementState;
	using FOnJson = TFunction<void(const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json)>;

	/** A call with a JSON body, or none. */
	void Send(const FString& Verb, const FString& Path, const TSharedPtr<FJsonObject>& Body, FOnJson OnDone);
	void SendBytes(const FString& Verb, const FString& Path, TArray<uint8> Body, const FString& ContentType, int32 MaxRetries, float Timeout, FOnJson OnDone);
	void Attempt(const TSharedRef<FPendingRequest>& Pending);
	void Finish(const TSharedRef<FPendingRequest>& Pending, const FSideQuestError& Error, const TSharedPtr<FJsonObject>& Json);
	void Report(const FString& AchievementId, int64 Progress, bool bNotify, FOnAchievement OnDone);
	void SendReport(const TSharedRef<FAchievementState>& State, const FString& AchievementId, int64 Progress, bool bNotify, FOnAchievement OnDone);
	FSideQuestError Fail(const FString& Code, const FString& Message);
	FString ResolveLeaderboard(const FString& InLeaderboardId) const;

	void HandleScreenshotCaptured(int32 Width, int32 Height, const TArray<FColor>& Bitmap);
	void HandleScreenshotProcessed();
	void StopWaitingForScreenshot();
	void FinishScreenshot(const FSideQuestError& Error, const FSideQuestScreenshotResult& Result);

	FString ApiUrl;
	FString Token;
	FString PlayerName;
	FString PlayerId;
	FString GameId;
	int32 LaunchOption = 0;
	FString LeaderboardId;

	/** What is known about each achievement, so that calls made every frame aren't a request every frame. */
	TMap<FString, TSharedPtr<FAchievementState>> Achievements;

	/** The game instance is gone, and with it what the callbacks captured. */
	bool bOver = false;

	bool bScreenshotPending = false;
	int32 ScreenshotQuality = 90;
	FOnScreenshot ScreenshotDone;
	FDelegateHandle ScreenshotCapturedHandle;
	FDelegateHandle ScreenshotProcessedHandle;
};
