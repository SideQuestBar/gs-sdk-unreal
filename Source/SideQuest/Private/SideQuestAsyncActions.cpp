// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

#include "SideQuestAsyncActions.h"

#include "SideQuestSubsystem.h"

void USideQuestAsyncAction::Begin(UObject* WorldContextObject)
{
	WorldContext = WorldContextObject;
	RegisterWithGameInstance(WorldContextObject);
}

USideQuestSubsystem* USideQuestAsyncAction::Subsystem(FSideQuestError& OutError) const
{
	USideQuestSubsystem* Result = USideQuestSubsystem::Get(WorldContext.Get());
	if (!Result)
	{
		OutError = FSideQuestError(TEXT("unavailable"), TEXT("There is no game instance to reach SideQuest through."));
	}
	return Result;
}

USideQuestSubmitScore* USideQuestSubmitScore::SubmitScore(UObject* WorldContextObject, double InScore, FString InMetadataJson, FString InLeaderboardId, FString InDetail)
{
	USideQuestSubmitScore* Action = NewObject<USideQuestSubmitScore>();
	Action->Score = InScore;
	Action->MetadataJson = InMetadataJson;
	Action->LeaderboardId = InLeaderboardId;
	Action->Detail = InDetail;
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestSubmitScore::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(FSideQuestScoreResult(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestSubmitScore> WeakThis(this);
	SideQuest->SubmitScore(Score, [WeakThis](const FSideQuestError& Error, const FSideQuestScoreResult& Result)
	{
		if (USideQuestSubmitScore* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	}, MetadataJson, LeaderboardId, Detail);
}

USideQuestGetLeaderboard* USideQuestGetLeaderboard::GetLeaderboard(UObject* WorldContextObject, ESideQuestPeriod InPeriod, int32 InLimit, int32 InOffset, FString InLeaderboardId, FString InKey)
{
	USideQuestGetLeaderboard* Action = NewObject<USideQuestGetLeaderboard>();
	Action->Period = InPeriod;
	Action->Limit = InLimit;
	Action->Offset = InOffset;
	Action->LeaderboardId = InLeaderboardId;
	Action->Key = InKey;
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestGetLeaderboard::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(FSideQuestLeaderboardPage(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestGetLeaderboard> WeakThis(this);
	SideQuest->GetLeaderboard([WeakThis](const FSideQuestError& Error, const FSideQuestLeaderboardPage& Result)
	{
		if (USideQuestGetLeaderboard* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	}, Period, Limit, Offset, LeaderboardId, Key);
}

USideQuestGetLeaderboards* USideQuestGetLeaderboards::GetLeaderboards(UObject* WorldContextObject)
{
	USideQuestGetLeaderboards* Action = NewObject<USideQuestGetLeaderboards>();
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestGetLeaderboards::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(TArray<FSideQuestLeaderboard>(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestGetLeaderboards> WeakThis(this);
	SideQuest->GetLeaderboards([WeakThis](const FSideQuestError& Error, const TArray<FSideQuestLeaderboard>& Result)
	{
		if (USideQuestGetLeaderboards* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	});
}

USideQuestGetAchievements* USideQuestGetAchievements::GetAchievements(UObject* WorldContextObject)
{
	USideQuestGetAchievements* Action = NewObject<USideQuestGetAchievements>();
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestGetAchievements::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(TArray<FSideQuestAchievement>(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestGetAchievements> WeakThis(this);
	SideQuest->GetAchievements([WeakThis](const FSideQuestError& Error, const TArray<FSideQuestAchievement>& Result)
	{
		if (USideQuestGetAchievements* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	});
}

USideQuestTakeScreenshot* USideQuestTakeScreenshot::TakeScreenshot(UObject* WorldContextObject, int32 InQuality, bool bInShowUI)
{
	USideQuestTakeScreenshot* Action = NewObject<USideQuestTakeScreenshot>();
	Action->Quality = InQuality;
	Action->bShowUI = bInShowUI;
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestTakeScreenshot::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(FSideQuestScreenshotResult(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestTakeScreenshot> WeakThis(this);
	SideQuest->TakeScreenshot([WeakThis](const FSideQuestError& Error, const FSideQuestScreenshotResult& Result)
	{
		if (USideQuestTakeScreenshot* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	}, Quality, bShowUI);
}

USideQuestGetMe* USideQuestGetMe::GetMe(UObject* WorldContextObject)
{
	USideQuestGetMe* Action = NewObject<USideQuestGetMe>();
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestGetMe::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(FSideQuestMe(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestGetMe> WeakThis(this);
	SideQuest->GetMe([WeakThis](const FSideQuestError& Error, const FSideQuestMe& Result)
	{
		if (USideQuestGetMe* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	});
}

USideQuestAchievementAction* USideQuestAchievementAction::UnlockAchievement(UObject* WorldContextObject, FString InAchievementId, bool bInNotify)
{
	USideQuestAchievementAction* Action = NewObject<USideQuestAchievementAction>();
	Action->AchievementId = InAchievementId;
	Action->bNotify = bInNotify;
	Action->Begin(WorldContextObject);
	return Action;
}

USideQuestAchievementAction* USideQuestAchievementAction::SetAchievementProgress(UObject* WorldContextObject, FString InAchievementId, int32 InProgress, bool bInNotify)
{
	USideQuestAchievementAction* Action = NewObject<USideQuestAchievementAction>();
	Action->AchievementId = InAchievementId;
	Action->Progress = InProgress;
	Action->bIsProgress = true;
	Action->bNotify = bInNotify;
	Action->Begin(WorldContextObject);
	return Action;
}

void USideQuestAchievementAction::Activate()
{
	FSideQuestError Unreachable;
	USideQuestSubsystem* SideQuest = Subsystem(Unreachable);
	if (!SideQuest)
	{
		OnFailure.Broadcast(FSideQuestAchievementResult(), Unreachable);
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<USideQuestAchievementAction> WeakThis(this);
	const auto Done = [WeakThis](const FSideQuestError& Error, const FSideQuestAchievementResult& Result)
	{
		if (USideQuestAchievementAction* Self = WeakThis.Get())
		{
			(Error.IsOk() ? Self->OnSuccess : Self->OnFailure).Broadcast(Result, Error);
			Self->SetReadyToDestroy();
		}
	};
	if (bIsProgress)
	{
		SideQuest->SetAchievementProgress(AchievementId, Progress, Done, bNotify);
	}
	else
	{
		SideQuest->UnlockAchievement(AchievementId, Done, bNotify);
	}
}
