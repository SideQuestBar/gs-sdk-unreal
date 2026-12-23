# SideQuest plugin for Unreal Engine 5

Leaderboards, achievements, screenshots and the signed-in player for games on [SideQuest](https://side-quest.bar) game stations, in C++ and in Blueprints.

- **One subsystem**, `USideQuestSubsystem`, and a Blueprint node for every call. Only engine modules, no third-party code.
- **Never stops the game.** Every call answers on the game thread with an error struct that says whether it worked.
- **Runs anywhere.** In the editor or on your own PC there is no token: every call answers `unavailable` at once, without a request.
- **Sends as little as it can.** Call it every frame if that is simplest: an achievement that is already unlocked, or progress that didn't grow, is answered from memory, and there is never more than one request per achievement on its way. Requests are retried when the network blinks.
- **Screenshots without a hitch**: the frame is encoded on a worker thread.

Written for Unreal Engine 5.3 and later, Windows (also through Proton), Linux and macOS. The API behind it is described in the developer guide on the SideQuest Stations website (**Developer → Guide → Leaderboards, achievements and the game API**).

## Install

1. Download the latest release from <https://github.com/SideQuestBar/gs-sdk-unreal/releases> (or clone this repository).
2. Put it in your project as `Plugins/SideQuest`, so that you have `Plugins/SideQuest/SideQuest.uplugin`.
3. Open the project. Unreal offers to build the plugin; accept. Then check **Edit → Plugins → SideQuest** is enabled.

The plugin is C++ source, so the project needs to be able to compile: a Blueprint-only project first needs one C++ class (**Tools → New C++ Class…**) and Visual Studio or the Linux toolchain installed.

To call it from your own C++ module, add it to your `.Build.cs`:

```csharp
PrivateDependencyModuleNames.Add("SideQuest");
```

## Blueprints

Every call is a node in the **SideQuest** category with **On Success** and **On Failure** pins:

| Node                                   |                                                                     |
| -------------------------------------- | ------------------------------------------------------------------- |
| **SideQuest Submit Score**             | Sends a score; answers with the player's best and rank per ranking. |
| **SideQuest Get Leaderboard**          | One page of a leaderboard, with the player's own entry.             |
| **SideQuest Get Leaderboards**         | Every leaderboard of the game.                                      |
| **SideQuest Unlock Achievement**       | Unlocks an achievement.                                             |
| **SideQuest Set Achievement Progress** | The total so far towards an achievement with a goal.                |
| **SideQuest Get Achievements**         | Every achievement with the player's progress.                       |
| **SideQuest Take Screenshot**          | Saves what is on screen to the player's gallery.                    |
| **SideQuest Get Me**                   | What the platform knows about the token.                            |

What the station tells your game is on the subsystem: search for **SideQuest Subsystem** in a graph, then **Is Available**, **Has Player**, **Get Player Name**, **Get Launch Option**, **Get Leaderboard Id**. It also has **Format Score** and the events **On Achievement Unlocked** and **On Request Failed**.

A typical end of a run: **SideQuest Submit Score** (Score from your game) → **On Success** → break **Result** → look up **Day** in **Rank** → show "#3 today".

## C++

```cpp
#include "SideQuestSubsystem.h"

void AMyGameMode::BeginPlay()
{
	Super::BeginPlay();
	if (const USideQuestSubsystem* SideQuest = USideQuestSubsystem::Get(this); SideQuest && SideQuest->HasPlayer())
	{
		ShowWelcome(SideQuest->GetPlayerName());
	}
}

void AMyGameMode::OnRunFinished(int32 Score)
{
	USideQuestSubsystem* SideQuest = USideQuestSubsystem::Get(this);
	if (!SideQuest)
	{
		return;
	}
	// The leaderboard of the launch option the player picked.
	SideQuest->SubmitScore(Score, [this](const FSideQuestError& Error, const FSideQuestScoreResult& Result)
	{
		if (Error.IsOk() && Result.Improved.Contains(ESideQuestPeriod::Day))
		{
			ShowBanner(FString::Printf(TEXT("New best today! #%d"), Result.RankIn(ESideQuestPeriod::Day)));
		}
	});
}

void AMyGameMode::OnRaceWon()
{
	// Whenever the condition is met. Sent once, then answered from memory.
	if (USideQuestSubsystem* SideQuest = USideQuestSubsystem::Get(this))
	{
		SideQuest->UnlockAchievement(TEXT("9d2f8a44-1c0b-4f0e-8a67-3f1d2c4b5e66"));
	}
}

void AMyGameMode::OnCoinCollected(int32 Coins)
{
	if (USideQuestSubsystem* SideQuest = USideQuestSubsystem::Get(this))
	{
		SideQuest->SetAchievementProgress(TEXT("5f0c5b0e-6f3a-4a52-9d53-0b9e5f1b7a11"), Coins);
	}
}
```

Callbacks run on the game thread: when the answer arrives, or before the call returns when nothing has to be sent (`unavailable`, an answer from memory). If the object a lambda captures can go away in between (an actor, a widget), capture a `TWeakObjectPtr` to it instead of `this`.

A call that is still on its way when the game quits can be lost, so quit once the last one has answered. No callback runs after the game instance has shut down.

### Calls

| `USideQuestSubsystem`                                               |                                                                                                      |
| ------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------- |
| `SubmitScore(Score, OnDone, MetadataJson, LeaderboardId, Detail)`   | Only the player's best per ranking is kept, so send every score. A time is sent in **milliseconds**. |
| `GetLeaderboard(OnDone, Period, Limit, Offset, LeaderboardId, Key)` | `Key` asks for an earlier day, month or year: `2026-12-16`, `2026-11`, `2025`.                       |
| `GetLeaderboards(OnDone)`                                           | Every leaderboard of your game.                                                                      |
| `UnlockAchievement(AchievementId, OnDone, bNotify)`                 | `bNotify = false` when your game shows its own "unlocked" message.                                   |
| `SetAchievementProgress(AchievementId, Progress, OnDone, bNotify)`  | For achievements with a goal: the **total so far**, not the increase. Reaching the goal unlocks it.  |
| `GetAchievements(OnDone)`                                           | Every achievement of your game with the player's progress.                                           |
| `TakeScreenshot(OnDone, Quality, bShowUI)`                          | At most 10 a minute per player.                                                                      |
| `UploadScreenshot(ImageBytes, OnDone, ContentType)`                 | An encoded PNG, JPEG or WebP, up to 16 MiB.                                                          |
| `GetMe(OnDone)`                                                     | What the platform knows about the token: the game, the player, `bTestMode`, `ExpiresAt`.             |
| `FormatScore(Score, Leaderboard)`                                   | A score the way SideQuest shows it: `12,345 pts`, `1:02.345`.                                        |
| `Configure(Settings)`                                               | Sets by hand what the environment provides.                                                          |
| `TimeoutSeconds` (10), `Retries` (2)                                | How long an attempt may take (a screenshot has a minute), and how often to try again.                |

Every `OnDone` is optional where the answer doesn't matter, and gets an `FSideQuestError` and the answer.

- `MetadataJson` is any JSON up to 1 KiB that you want back with the score.
- `Detail` is a short text about the run (the car, the character) that players see in parentheses next to the score, cut to 64 characters.
- `LeaderboardId` defaults to the one of the launch option the player picked.
- `bNewlyUnlocked` is `true` for one call only, however often you make it.
- An achievement the platform refused (`not_found`, `no_player`…) isn't asked about again for a minute: until then, the call answers with the same error.

### What the station tells your game

`IsAvailable()`, `HasPlayer()`, `GetPlayerName()`, `GetPlayerId()`, `GetGameId()`, `GetLaunchOption()` and `GetLeaderboardId()` are read once from the `SIDEQUEST_*` environment variables the launcher sets (a Windows build started through Proton gets them as well). The player and the game's id are also in the token, so they are there when it is the only thing that is set.

A guest still gets a token: leaderboards and achievements can be read, but scores and unlocks answer `no_player`.

## Errors

`FSideQuestError` has `Code` (empty when the call succeeded: `IsOk()`), `Message` and `Status`, the HTTP status (0 when no answer came).

| `Code`                                                             |                                                                |
| ------------------------------------------------------------------ | -------------------------------------------------------------- |
| `unavailable`                                                      | No token: the game wasn't started by a station.                |
| `network`, `timeout`                                               | No answer, after the retries.                                  |
| `bad_response`                                                     | An answer that isn't the platform's: a proxy, a login page.    |
| `no_leaderboard`                                                   | No id given, and the launch option has no leaderboard.         |
| `no_player`                                                        | A guest: nobody is signed in on the station.                   |
| `player_session_ended`                                             | The player signed out while the game was running.              |
| `score_refused`                                                    | Outside the leaderboard's accepted range, or not a number.     |
| `not_found`                                                        | No leaderboard or achievement with that id in your game.       |
| `period_not_enabled`, `bad_period_key`, `no_goal`, `bad_request`   | The request doesn't fit the leaderboard or achievement.        |
| `not_an_image`, `too_large`, `rate_limited`                        | Screenshots: not PNG/JPEG/WebP, over 16 MiB, over 10 a minute. |
| `busy`                                                             | Screenshots: one is already being taken.                       |
| `storage_full`                                                     | Screenshots: no room for it on the platform right now.         |
| `token_missing`, `token_invalid`, `token_expired`, `token_revoked` | The token isn't accepted.                                      |
| `http_502` and the like                                            | An error without a code of its own, by its HTTP status.        |

None of them should stop the game. Failed calls are written to the log (category `LogSideQuest`) and broadcast on **On Request Failed**.

## Screenshots

**SideQuest Take Screenshot** uses the engine's own screenshot request, so it captures what the player sees, with or without the UI. While it waits for the frame (one frame, normally) a screenshot requested by something else is handed to the plugin too, instead of being written to disk.

It answers `not_an_image` on an HDR display output, which the engine can't hand over, and when no frame is drawn for five seconds (a minimised window).

## Test on your own machine

On your listing's **Leaderboards** or **Achievements** tab, **Create a test token**. It acts as you and works like a station's, except that nothing it sends is stored: answers come back with `bStored` false, and an achievement can be unlocked again the next time the game starts.

Start the editor or your packaged game from a shell that has the variables:

```bash
export SIDEQUEST_API_URL=https://gs.side-quest.bar/api/game/v1
export SIDEQUEST_TOKEN=eyJhbGciOi…
export SIDEQUEST_LEADERBOARD=b3177276-dd67-406d-aa14-94e7e814ed2a
./MyGame.sh
```

`SIDEQUEST_LEADERBOARD` is yours to add: on a station it is the leaderboard of the launch option, the one `SubmitScore` uses when you don't name another. Copy its id from the Leaderboards tab.

On Windows, `set SIDEQUEST_TOKEN=…` in a command prompt before starting the editor from it. Or call **Configure** on the subsystem with the address, the token and the leaderboard while you test. Don't ship a token.

## Develop

```bash
Tests/run.sh    # the plugin's code against a mock of the API (needs python3, a C++20 compiler and libcurl)
```

It doesn't need Unreal: the code runs on a small stand-in for the engine (`Tests/StandIn.h`). Build the plugin in a project as well before a release.

## License

MIT
