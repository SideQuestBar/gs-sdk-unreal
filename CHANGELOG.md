# Changelog

## 1.1.0

- `Detail` in `SubmitScore`, its Blueprint node and `FSideQuestLeaderboardEntry`: a short text about the run (the car, the character), shown in parentheses next to the score.
- Achievements can be called every frame: there is never more than one request per achievement on its way, progress reported meanwhile goes out once, as the highest value, and an achievement the platform refused isn't asked about again for a minute.
- With a test token, the player is you instead of a guest, and `GetGameId` answers: they are read from the token when they are left out. An achievement is newly unlocked once per run, as on a station.
- `TakeScreenshot` gives up after five seconds without a frame (a minimised window) instead of waiting for one, and no longer has the engine write a file on an HDR display output.
- No callback runs after the game instance has shut down.
- `MetadataJson` can be any JSON, and scores keep all their digits: they were cut to six decimals.
- A screenshot has a minute to upload.
- `FormatScore` rounds halves up, like the website: 1.005 is `1.01`.

## 1.0.0

- First release: the environment, leaderboards, achievements, screenshots and `GetMe`, in C++ and Blueprints.
