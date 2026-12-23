// The plugin against mock_server.py. Run with run.sh.
#include "SideQuestAsyncActions.h"
#include "SideQuestSubsystem.h"

#include <fstream>
#include <iostream>

using std::string;
using std::vector;

static const string Board = "b3177276-dd67-406d-aa14-94e7e814ed2a";
static const string Goal = "5f0c5b0e-6f3a-4a52-9d53-0b9e5f1b7a11";
static const string Plain = "9d2f8a44-1c0b-4f0e-8a67-3f1d2c4b5e66";
static const string Url = std::getenv("MOCK_API_URL") ? std::getenv("MOCK_API_URL") : "";

static int Checked, Failed;
static UGameInstance Game;
static USideQuestSubsystem* SideQuest;
static vector<string> Failures, Unlocked;

static void Check(const string& What, bool bPassed)
{
	++Checked;
	if (bPassed) return;
	++Failed;
	std::cout << "FAILED: " << What << std::endl;
}

static FString Wide(const string& Text) { return UTF8_TO_TCHAR(Text.c_str()); }
static string Narrow(const FString& Text) { return Engine::Narrow(Text); }

// --- The game's loop ---

template <typename F>
static bool Until(F Condition, double Seconds = 5.0)
{
	for (const double End = FPlatformTime::Seconds() + Seconds; !Condition();)
	{
		if (FPlatformTime::Seconds() > End) return false;
		Engine::Tick();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return true;
}
static void Play(double Seconds) { Until([] { return false; }, Seconds); }
/** Time goes by without anything happening. */
static void Skip(double Seconds) { Engine::Skipped += Seconds; Engine::Tick(); }

/** What a call answered, once it did. */
template <typename T>
struct TAnswer
{
	int Times = 0;
	FSideQuestError Error;
	T Value{};
	string Code() const { return Times == 0 ? "no answer" : Times > 1 ? "answered " + std::to_string(Times) + " times" : Error.IsOk() ? "ok" : Narrow(Error.Code); }
	bool Ok() const { return Code() == "ok"; }
};
template <typename T>
static auto Into(const std::shared_ptr<TAnswer<T>>& Answer)
{
	return [Answer](const FSideQuestError& Error, const T& Value) { ++Answer->Times; Answer->Error = Error; Answer->Value = Value; };
}
template <typename T, typename F>
static std::shared_ptr<TAnswer<T>> Start(F Call) { auto Answer = std::make_shared<TAnswer<T>>(); Call(Into(Answer)); return Answer; }
template <typename T, typename F>
static TAnswer<T> Await(F Call) { const auto Answer = Start<T>(Call); Until([&] { return Answer->Times > 0; }); return *Answer; }

static auto Me() { return Await<FSideQuestMe>([](auto Done) { SideQuest->GetMe(Done); }); }
static auto Boards() { return Await<TArray<FSideQuestLeaderboard>>([](auto Done) { SideQuest->GetLeaderboards(Done); }); }
static auto Page(ESideQuestPeriod Period = ESideQuestPeriod::LeaderboardDefault) { return Await<FSideQuestLeaderboardPage>([=](auto Done) { SideQuest->GetLeaderboard(Done, Period); }); }
static auto Submit(double Score, const string& Metadata = "", const string& Detail = "") { return Await<FSideQuestScoreResult>([&](auto Done) { SideQuest->SubmitScore(Score, Done, Wide(Metadata), FString(), Wide(Detail)); }); }
static auto List() { return Await<TArray<FSideQuestAchievement>>([](auto Done) { SideQuest->GetAchievements(Done); }); }
static auto StartUnlock(const string& Id, bool bNotify = true) { return Start<FSideQuestAchievementResult>([&](auto Done) { SideQuest->UnlockAchievement(Wide(Id), Done, bNotify); }); }
static auto StartProgress(const string& Id, int32 Value, bool bNotify = true) { return Start<FSideQuestAchievementResult>([&](auto Done) { SideQuest->SetAchievementProgress(Wide(Id), Value, Done, bNotify); }); }
static auto Unlock(const string& Id) { return Await<FSideQuestAchievementResult>([&](auto Done) { SideQuest->UnlockAchievement(Wide(Id), Done); }); }
static auto Progress(const string& Id, int32 Value) { return Await<FSideQuestAchievementResult>([&](auto Done) { SideQuest->SetAchievementProgress(Wide(Id), Value, Done); }); }
static auto Shot(int32 Quality = 90, bool bShowUI = true) { return Await<FSideQuestScreenshotResult>([=](auto Done) { SideQuest->TakeScreenshot(Done, Quality, bShowUI); }); }
static auto Upload(const TArray<uint8>& Bytes) { return Await<FSideQuestScreenshotResult>([&](auto Done) { SideQuest->UploadScreenshot(Bytes, Done); }); }

/** Tells the mock server what to do next, and gives the requests it got until now. */
static vector<string> Mock(const string& State = "{}")
{
	string Answer;
	CURL* Curl = curl_easy_init();
	curl_easy_setopt(Curl, CURLOPT_URL, (Url + "/mock").c_str());
	curl_easy_setopt(Curl, CURLOPT_POSTFIELDS, State.c_str());
	curl_easy_setopt(Curl, CURLOPT_WRITEDATA, &Answer);
	curl_easy_setopt(Curl, CURLOPT_WRITEFUNCTION, +[](char* Data, size_t Size, size_t Count, void* Out) { static_cast<string*>(Out)->append(Data, Size * Count); return Size * Count; });
	const CURLcode Result = curl_easy_perform(Curl);
	curl_easy_cleanup(Curl);
	check(Result == CURLE_OK);
	vector<string> Requests;
	for (size_t At = Answer.find('[') + 1, End; (At = Answer.find('"', At)) != string::npos; At = End + 1) { End = Answer.find('"', At + 1); Requests.push_back(Answer.substr(At + 1, End - At - 1)); }
	return Requests;
}

static FSideQuestSettings Settings(const string& Token = "test-token", const string& ApiUrl = Url)
{
	FSideQuestSettings Result;
	Result.ApiUrl = Wide(ApiUrl);
	Result.Token = Wide(Token);
	return Result;
}

/** A new run of the game, with the environment as it is. */
static void Launch()
{
	if (SideQuest) SideQuest->Deinitialize();
	delete SideQuest;
	Game.Subsystem = SideQuest = new USideQuestSubsystem();
	FSubsystemCollectionBase Collection;
	SideQuest->Initialize(Collection);
	Failures.clear();
	Unlocked.clear();
	SideQuest->OnRequestFailed.AddLambda([](const FSideQuestError& Error) { Failures.push_back(Narrow(Error.Code)); });
	SideQuest->OnAchievementUnlocked.AddLambda([](const FString& Id, const FSideQuestAchievementResult& Result) { check(Result.bNewlyUnlocked); Unlocked.push_back(Narrow(Id)); });
	Engine::Logged.clear();
	Mock();
}

/** A new run on a station, as Reese. */
static void Launch(const string& State)
{
	Launch();
	FSideQuestSettings On = Settings();
	On.PlayerName = TEXT("Reese");
	On.PlayerId = TEXT("p1");
	On.LeaderboardId = Wide(Board);
	SideQuest->Configure(On);
	Mock(State);
}

static string Base64(const string& In)
{
	static const char* const Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	string Out;
	for (size_t At = 0; At < In.size(); At += 3)
	{
		uint32 Bits = 0;
		for (size_t Byte = 0; Byte < 3; ++Byte) Bits = Bits << 8 | (At + Byte < In.size() ? static_cast<uint8>(In[At + Byte]) : 0);
		for (size_t Digit = 0; Digit < 4 && At + Digit <= In.size(); ++Digit) Out += Alphabet[Bits >> (18 - 6 * Digit) & 63];
	}
	return Out;
}
static string Token(const string& Claims) { return "e30." + Base64(Claims) + ".c2ln"; }

// --- The checks ---

static void Environment()
{
	Launch();
	Check("unavailable without a token", !SideQuest->IsAvailable() && !SideQuest->HasPlayer());
	Check("nothing is sent", Submit(10).Code() == "unavailable" && Unlock(Plain).Code() == "unavailable" && Shot().Code() == "unavailable" && Me().Code() == "unavailable");
	SideQuest->UnlockAchievement(Wide(Plain));
	SideQuest->SubmitScore(10);
	Check("and nothing said", Failures.empty() && Engine::Logged.empty() && Mock().empty());

	setenv("SIDEQUEST_API_URL", (Url + "//").c_str(), 1);
	setenv("SIDEQUEST_TOKEN", "test-token", 1);
	setenv("SIDEQUEST_USERNAME", "Zoë 🎮", 1);
	setenv("SIDEQUEST_PLAYER_ID", "p1", 1);
	setenv("SIDEQUEST_GAME_ID", "racer", 1);
	setenv("SIDEQUEST_LAUNCH_OPTION", "2", 1);
	setenv("SIDEQUEST_LEADERBOARD", Board.c_str(), 1);
	Launch();
	Check("available", SideQuest->IsAvailable() && SideQuest->HasPlayer());
	Check("environment", Narrow(SideQuest->GetPlayerName()) == "Zoë 🎮" && Narrow(SideQuest->GetPlayerId()) == "p1" && Narrow(SideQuest->GetGameId()) == "racer"
		&& SideQuest->GetLaunchOption() == 2 && Narrow(SideQuest->GetLeaderboardId()) == Board);
	Check("the address without its slashes", Me().Ok() && Mock() == vector<string>{ "GET /me" });
	Check("found from an object of the game", USideQuestSubsystem::Get(&Game) == SideQuest && USideQuestSubsystem::Get(nullptr) == nullptr);

	// A test token comes with fewer variables, but says who it is for.
	SideQuest->Configure(Settings(Token(R"({"sub":"p7","name":"Zoë 🎮","game":"racer"})")));
	Check("the player of the token", SideQuest->HasPlayer() && Narrow(SideQuest->GetPlayerId()) == "p7" && Narrow(SideQuest->GetPlayerName()) == "Zoë 🎮" && Narrow(SideQuest->GetGameId()) == "racer");
	FSideQuestSettings Both = Settings(Token(R"({"sub":"p7","name":"Zoë","game":"racer"})"));
	Both.PlayerId = TEXT("p1");
	Both.PlayerName = TEXT("Reese");
	Both.GameId = TEXT("other");
	SideQuest->Configure(Both);
	Check("the station's variables win", Narrow(SideQuest->GetPlayerId()) == "p1" && Narrow(SideQuest->GetPlayerName()) == "Reese" && Narrow(SideQuest->GetGameId()) == "other");
	// Every length there is to pad, and what base64 for URLs writes differently.
	for (const char* const Name : { "a", "ab", "abc", "abcd", ">>>>\?\?\?\?", "ÿþýüûúù" })
	{
		SideQuest->Configure(Settings(Token(string(R"({"sub":"p7","name":")") + Name + "\"}")));
		Check(string("the name ") + Name, Narrow(SideQuest->GetPlayerName()) == Name);
	}
	for (const string& Odd : { Token("{}"), Token("[]"), Token("null"), Token("{\"sub\":"), string("a.%%.c"), string("a.b"), string(".."), string("a..c"), string("a.b.c.d"), string("a.abcde.c") })
	{
		SideQuest->Configure(Settings(Odd));
		Check("a guest with " + Odd, SideQuest->IsAvailable() && !SideQuest->HasPlayer() && SideQuest->GetPlayerName().IsEmpty());
	}
}

static void EveryCall()
{
	Launch("{}");
	const auto Who = Me();
	Check("me", Who.Ok() && Who.Value.bHasPlayer && Narrow(Who.Value.GameSlug) == "racer" && Narrow(Who.Value.PlayerName) == "Reese" && !Who.Value.bTestMode
		&& Who.Value.LaunchOption == 1 && Who.Value.PlayerSessionEnded.IsEmpty() && Who.Value.ExpiresAt.GetTicks() == 639343584000000000LL);

	const auto Score = Submit(1200, R"({"carColour":"red","laps":[1,2.5]})", "Skyline \"GT\" 🏎");
	Check("score", Score.Ok() && Score.Value.bStored && Score.Value.Score == 1200 && Score.Value.RankIn(ESideQuestPeriod::Day) == 1 && Score.Value.RankIn(ESideQuestPeriod::Year) == 0);
	Check("improved", Score.Value.Improved.Num() == 2 && Score.Value.Improved.Contains(ESideQuestPeriod::All) && Score.Value.Best.FindRef(ESideQuestPeriod::All) == 1200 && Score.Value.Best.Num() == 2);
	Check("no better", Submit(5).Value.Improved.Num() == 0);

	const auto Top = Page(ESideQuestPeriod::All);
	Check("leaderboard", Top.Ok() && Top.Value.Period == ESideQuestPeriod::All && Narrow(Top.Value.PeriodKey) == "all" && Top.Value.Total == 1 && Top.Value.Leaderboard.bHasMaxScore && Top.Value.Leaderboard.MaxScore == 1000000);
	Check("entry", Top.Value.Entries.Num() == 1 && Top.Value.Entries[0].bIsMe && Top.Value.Entries[0].Rank == 1 && Narrow(Top.Value.Entries[0].PlayerId) == "p1" && Narrow(Top.Value.Entries[0].Name) == "Reese");
	Check("my entry", Top.Value.bHasMe && Top.Value.Me.Score == 1200 && Top.Value.Me.AchievedAt.GetTicks() == 639331170071950000LL);
	Check("detail", Narrow(Top.Value.Me.Detail) == "Skyline \"GT\" 🏎");
	Check("metadata", Narrow(Top.Value.Me.MetadataJson) == R"({"carColour":"red","laps":[1,2.5]})");
	Mock();
	Await<FSideQuestLeaderboardPage>([](auto Done) { SideQuest->GetLeaderboard(Done, ESideQuestPeriod::Day, 5, 20, FString(), TEXT("2026-12-16")); });
	Await<FSideQuestLeaderboardPage>([](auto Done) { SideQuest->GetLeaderboard(Done, ESideQuestPeriod::LeaderboardDefault, 10, 0, TEXT("a/b ?é")); });
	Check("asks for what was asked", Mock() == vector<string>{ "GET /leaderboards/" + Board + "?limit=5&period=day&key=2026-12-16&offset=20", "GET /leaderboards/a%2Fb%20%3F%C3%A9?limit=10" });
	for (const char* const Json : { "3", "\"red\"", "[1,2]", "true", " {} " })
	{
		Submit(1300, Json);
		string Same = Json;
		std::erase(Same, ' ');
		Check(string("metadata ") + Json, Narrow(Page().Value.Me.MetadataJson) == Same);
		Mock();
	}
	Submit(1300);
	Check("no metadata, no detail", Page().Value.Me.MetadataJson.IsEmpty() && Page().Value.Me.Detail.IsEmpty());
	Submit(0.1);
	Check("only what there is", Engine::Sent.back().ends_with("\n\n{\"score\":0.10000000000000001}"));

	const auto All = Boards();
	Check("leaderboards", All.Ok() && All.Value.Num() == 1 && Narrow(All.Value[0].Id) == Board && Narrow(All.Value[0].Unit) == "pts" && All.Value[0].bHighestWins && !All.Value[0].bIsTime && All.Value[0].Periods.Num() == 2);

	Launch("{}");
	const auto First = Unlock(Plain);
	Check("unlock", First.Ok() && First.Value.bNewlyUnlocked && First.Value.bUnlocked && First.Value.UnlockedAt.GetTicks() > 0);
	const auto Again = Unlock(Plain);
	Check("unlock again, from memory", Again.Ok() && Again.Value.bUnlocked && !Again.Value.bNewlyUnlocked && Mock().size() == 1);
	const auto Some = Progress(Goal, 37);
	Check("progress", Some.Ok() && Some.Value.Progress == 37 && Some.Value.Goal == 100 && !Some.Value.bUnlocked);
	Check("no more than before", Progress(Goal, 37).Ok() && Progress(Goal, 5).Value.Progress == 37 && Mock().size() == 1);
	Mock();
	Check("goal", Progress(Goal, 100).Value.bNewlyUnlocked && !Progress(Goal, 200).Value.bNewlyUnlocked);
	Check("unlocked event", Unlocked == vector<string>{ Plain, Goal });
	Check("achievements", List().Ok() && List().Value.Num() == 2 && List().Value[1].bHidden && List().Value[1].Goal == 100 && !List().Value[0].bUnlocked);
	Check("nothing failed", Failures.empty() && Engine::Logged.empty());

	SideQuest->UnlockAchievement(TEXT("nope"), nullptr, false);
	Check("without the station's message", Engine::Sent.back().ends_with("\n\n{\"notify\":false}"));
	SideQuest->SetAchievementProgress(TEXT("nor"), 3, nullptr, false);
	Check("nor for progress", Engine::Sent.back().ends_with("\n\n{\"progress\":3,\"notify\":false}"));

	// The version is written in two places.
	std::ifstream File("../SideQuest.uplugin");
	const string Descriptor((std::istreambuf_iterator<char>(File)), {});
	const size_t At = Descriptor.find("\"VersionName\": \"") + 16;
	Check("says which version it is", Engine::Sent.back().find("User-Agent: sqb-gs-sdk-unreal/" + Descriptor.substr(At, Descriptor.find('"', At) - At) + "\n") != string::npos);
	Until([] { return Mock().empty(); });
}

static void Errors()
{
	Launch("{}");
	const auto Refused = Submit(5000000);
	Check("refused", Refused.Code() == "score_refused" && Refused.Error.Status == 400 && Narrow(Refused.Error.Message) == "The score is above this leaderboard's maximum." && !Refused.Value.bStored);
	Check("period", Page(ESideQuestPeriod::Year).Code() == "period_not_enabled");
	Mock();
	Check("not a number", Submit(NAN).Code() == "score_refused" && Submit(INFINITY).Code() == "score_refused");
	for (const char* const Json : { "{car:1}", "{", "1,\"score\":", "nope", " " }) Check(string("metadata ") + Json, Submit(1, Json).Code() == "score_refused");
	Check("negative progress", Progress(Goal, -1).Code() == "bad_request");
	Check("none of it is sent", Mock().empty());
	Check("failed event", Failures == vector<string>{ "score_refused", "period_not_enabled", "score_refused", "score_refused", "score_refused", "score_refused", "score_refused", "score_refused", "score_refused", "bad_request" });
	Check("and logged", Engine::Logged.size() == 10 && Engine::Logged[0] == "LogSideQuest: Warning: POST /leaderboards/" + Board + "/scores: score_refused: The score is above this leaderboard's maximum.");
	Submit(1, "1,\"score\":5");
	Check("metadata stays in its place", Engine::Sent.back().ends_with("\n\n{\"score\":1,\"metadata\":1}"));

	SideQuest->Configure(Settings());
	Check("no leaderboard", Submit(1).Code() == "no_leaderboard" && Page().Code() == "no_leaderboard");
	SideQuest->Configure(Settings("wrong"));
	Check("wrong token", Me().Code() == "token_invalid");

	Launch("{\"fail_next\":2}");
	Check("two retries", Submit(1300).Ok() && Mock().size() == 3 && Failures.empty());
	SideQuest->Retries = 0;
	Mock("{\"fail_next\":1}");
	Check("none when none are wanted", Submit(1300).Code() == "http_503" && Mock().size() == 1);
	SideQuest->Configure(Settings("test-token", "http://127.0.0.1:9/api/game/v1"));
	Check("no network", Me().Code() == "network");
	SideQuest->Retries = 1;
	Engine::Sent.clear();
	Check("which may come back", Me().Code() == "network" && Engine::Sent.size() == 2);

	SideQuest->Retries = 2;
	for (const auto Refusal : { Engine::ERefusal::AtOnce, Engine::ERefusal::Quiet, Engine::ERefusal::Later })
	{
		Engine::Refusal = Refusal;
		SideQuest->Configure(Settings("test-token", "gs.side-quest.bar"));
		const auto Answer = Start<FSideQuestMe>([](auto Done) { SideQuest->GetMe(Done); });
		const auto Achievement = StartUnlock(Plain);
		Until([&] { return Answer->Times > 0 && Achievement->Times > 0; });
		for (int Later = 0; Later < 3; ++Later) Skip(2.0);
		Check("a request that can't start " + std::to_string(static_cast<int>(Refusal)), Answer->Code() == "network" && Achievement->Code() == "network");
	}
	Engine::Refusal = Engine::ERefusal::AtOnce;

	// A retry goes where the first attempt went, whatever has been configured since.
	Launch("{\"fail_next\":1}");
	const auto Slow = Start<FSideQuestScoreResult>([](auto Done) { SideQuest->SubmitScore(7, Done); });
	Until([] { return FTSTicker::GetCoreTicker().Num() > 0; });
	SideQuest->Configure(Settings("other", "http://127.0.0.1:9"));
	Until([&] { return Slow->Times > 0; });
	Check("a retry is for the same player", Slow->Ok());
}

static void Timeouts()
{
	Launch("{\"delay\":1.4}");
	SideQuest->Retries = 0;
	SideQuest->TimeoutSeconds = 0.1f;
	const auto Late = Start<FSideQuestMe>([](auto Done) { SideQuest->GetMe(Done); });
	const auto Picture = Start<FSideQuestScreenshotResult>([](auto Done) { SideQuest->TakeScreenshot(Done); });
	Until([&] { return Late->Times > 0 && Picture->Times > 0; });
	Check("timeout", Late->Code() == "timeout" && Narrow(Late->Error.Message) == "No answer within 1 s.");
	Check("a minute to upload", Picture->Ok());
}

// Calls made every frame, or many at once, are not a request each.
static void EveryFrame()
{
	using FAnswers = vector<std::shared_ptr<TAnswer<FSideQuestAchievementResult>>>;
	const auto Wait = [](const FAnswers& Answers) { Until([&] { return std::all_of(Answers.begin(), Answers.end(), [](const auto& Each) { return Each->Times > 0; }); }); Play(0.01); };
	const auto Newly = [](const FAnswers& Answers) { return std::count_if(Answers.begin(), Answers.end(), [](const auto& Each) { return Each->Value.bNewlyUnlocked; }); };

	Launch("{\"delay\":0.1}");
	FAnswers Calls;
	for (int Frame = 0; Frame < 40; ++Frame) { Calls.push_back(StartUnlock(Plain)); Play(0.004); }
	Wait(Calls);
	Check("one unlock request", Mock() == vector<string>{ "POST /achievements/" + Plain + "/unlock" });
	Check("each call is answered once", std::all_of(Calls.begin(), Calls.end(), [](const auto& Each) { return Each->Ok() && Each->Value.bUnlocked; }));
	Check("one new unlock, for the first", Newly(Calls) == 1 && Calls[0]->Value.bNewlyUnlocked && Unlocked == vector<string>{ Plain });

	Launch("{\"delay\":0.05}");
	Calls.clear();
	for (const int32 Value : { 1, 2, 60, 3, 100, 40 }) Calls.push_back(StartProgress(Goal, Value));
	Wait(Calls);
	vector<int32> Reached;
	for (const auto& Each : Calls) Reached.push_back(Each->Ok() ? Each->Value.Progress : -1);
	Check("the highest progress goes out", Mock().size() == 2 && Engine::Sent.back().ends_with("\n\n{\"progress\":100}"));
	Check("and answers the others", Reached == vector<int32>{ 1, 100, 100, 100, 100, 100 });
	Check("one new unlock among them", Newly(Calls) == 1 && Unlocked == vector<string>{ Goal });

	Launch("{\"delay\":0.05}");
	Calls = { StartProgress(Goal, 5), StartProgress(Goal, 4), StartUnlock(Goal), StartProgress(Goal, 7) };
	Wait(Calls);
	Check("an unlock is more than any progress", Mock().back() == "POST /achievements/" + Goal + "/unlock" && Calls[1]->Value.Progress == 5 && Calls[3]->Value.bUnlocked);

	// Without anyone waiting for the answers.
	Launch("{\"delay\":0.05}");
	for (int32 Value = 1; Value <= 50; ++Value) SideQuest->SetAchievementProgress(Wide(Goal), Value, nullptr, Value != 2);
	Until([] { return Engine::Sent.back().find("\"progress\":50") != string::npos; });
	Check("nobody waiting", Engine::Sent.back().ends_with("\n\n{\"progress\":50,\"notify\":false}"));
	Play(0.15);
	Check("the last value arrives", Mock().size() == 2 && Progress(Goal, 50).Ok() && Mock().empty());

	Launch("{\"delay\":0.02,\"fail_next\":2}");
	SideQuest->Retries = 0;
	Calls = { StartProgress(Goal, 1), StartProgress(Goal, 60) };
	Wait(Calls);
	Calls = { StartProgress(Goal, 30), StartProgress(Goal, 40) };
	Wait(Calls);
	Check("the highest of those that wait", Engine::Sent.back().ends_with("\n\n{\"progress\":40}") && Calls[1]->Value.Progress == 40);

	Launch("{\"delay\":0.05,\"fail_next\":1}");
	SideQuest->Retries = 0;
	Calls.clear();
	for (int Call = 0; Call < 10; ++Call) Calls.push_back(StartUnlock(Plain));
	Wait(Calls);
	Check("a failure is shared", std::all_of(Calls.begin(), Calls.end(), [](const auto& Each) { return Each->Code() == "http_503"; }) && Mock().size() == 1 && Failures.size() == 1);
	Check("and may pass", Unlock(Plain).Ok());

	// Another player starts anew, also when an answer for the last one comes in after.
	Launch("{\"delay\":0.05}");
	const auto Before = StartUnlock(Plain);
	SideQuest->Configure(Settings());
	const auto After = StartUnlock(Plain);
	Wait({ Before, After });
	Check("another player", Before->Ok() && After->Ok() && Mock().size() == 2);

	// From within an answer.
	Launch("{}");
	int Nested = 0;
	SideQuest->SetAchievementProgress(Wide(Goal), 10, [&](const FSideQuestError&, const FSideQuestAchievementResult&)
	{
		SideQuest->SetAchievementProgress(Wide(Goal), 10, [&](const FSideQuestError& Error, const FSideQuestAchievementResult& Result) { Nested += Error.IsOk() && Result.Progress == 10; });
		SideQuest->SetAchievementProgress(Wide(Goal), 20, [&](const FSideQuestError& Error, const FSideQuestAchievementResult& Result) { Nested += Error.IsOk() && Result.Progress == 20; });
		SideQuest->Configure(Settings());
	});
	SideQuest->SetAchievementProgress(Wide(Goal), 15);
	Check("from within an answer", Until([&] { return Nested == 2; }));

	// A test token behaves like a station's, but stores nothing.
	Launch("{\"stored\":false}");
	const auto First = Unlock(Plain);
	Check("test token", First.Ok() && !First.Value.bStored && First.Value.bNewlyUnlocked);
	Check("test token, again", Unlock(Plain).Value.bUnlocked && !Unlock(Plain).Value.bNewlyUnlocked && Mock("{\"stored\":true}").size() == 1);
}

static void Refusals()
{
	Launch("{}");
	for (int Call = 0; Call < 3; ++Call) Check("refused " + std::to_string(Call), Unlock("nope").Code() == "not_found" && Unlock("nope").Error.Status == 404);
	Check("not asked again, nor said", Mock().size() == 1 && Failures.size() == 1 && Engine::Logged.size() == 1);
	Check("no goal", Progress(Plain, 3).Code() == "no_goal" && Progress(Plain, 4).Code() == "no_goal" && Mock().size() == 1);
	Check("an unlock is another matter", Unlock(Plain).Ok());
	Check("nor without an answer to give", (SideQuest->UnlockAchievement(TEXT("nope")), Mock().size() == 1));
	Check("the largest number is progress", Progress(Goal, MAX_int32).Ok() && Mock().back() == "POST /achievements/" + Goal + "/progress");
	Skip(59.0);
	Check("within a minute", Unlock("nope").Code() == "not_found" && Mock().empty());
	Skip(1.5);
	Check("asked again after one", Unlock("nope").Code() == "not_found" && Mock().size() == 1);
	SideQuest->Configure(Settings());
	Check("or for another player", Unlock("nope").Code() == "not_found" && Mock().size() == 1);
}

// What a proxy or a login page answers.
static void OddAnswers()
{
	Launch("{}");
	for (const string& Body : { string(), string("null"), string("[]"), string("[{}]"), string("<html>Sign in to the wifi</html>"), string("{\\\"leaderboards\\\":"), string("3") })
	{
		Mock("{\"answer_with\":[200,\"" + Body + "\"]}");
		Check("odd answer " + Body, Boards().Code() == "bad_response" && Unlock(Plain).Code() == "bad_response");
	}
	Mock("{\"answer_with\":[200,\"{}\"]}");
	Check("nothing in it", Page().Ok() && !Page().Value.bHasMe && List().Value.Num() == 0 && Me().Ok() && !Me().Value.bHasPlayer);
	Mock(R"({"answer_with":[200,"{\"leaderboards\":[null,3,{}],\"entries\":[null,{}],\"improved\":[\"week\",1,null],\"best\":3,\"me\":[]}"]})");
	Check("nor what was expected", Boards().Value.Num() == 1 && Page().Value.Entries.Num() == 1 && Submit(1).Value.Improved.Num() == 0);
	Launch("{\"answer_with\":[404,\"404 page not found\"]}");
	const auto Proxy = Unlock(Plain);
	Check("a proxy's 404", Proxy.Code() == "http_404" && Narrow(Proxy.Error.Message) == "HTTP 404");
	Mock();
	Check("is not the platform's", Unlock(Plain).Ok());
	Launch(R"({"answer_with":[503,"{\"statusMessage\":\"Later\",\"data\":{\"code\":\"busy_now\"}}"]})");
	SideQuest->Retries = 0;
	Check("nor is a failure a refusal", Unlock(Plain).Code() == "busy_now" && Unlock(Plain).Code() == "busy_now" && Mock().size() == 2);
}

static void Screenshots()
{
	Launch("{}");
	const auto Picture = Shot(400);
	Check("screenshot", Picture.Ok() && Picture.Value.bStored && Narrow(Picture.Value.Format) == "jpg" && Narrow(Picture.Value.Id) == "shot-1");
	Check("encoded on a worker", Engine::LastImage == "jpg 64x36 q100 321 sRGB worker" && Engine::LastFrame == "with the UI");
	Check("sent as what it is", Engine::Sent.back().find("\nContent-Type: image/jpeg\n") != string::npos);
	Check("without the UI", Shot(0, false).Ok() && Engine::LastFrame == "without the UI" && Engine::LastImage.find(" q1 ") != string::npos);
	const auto One = Start<FSideQuestScreenshotResult>([](auto Done) { SideQuest->TakeScreenshot(Done); });
	Check("one at a time", Shot().Code() == "busy");
	Until([&] { return One->Times > 0; });
	Check("then the next", One->Ok() && Shot().Ok());
	Mock();
	SideQuest->TakeScreenshot();
	Check("without anyone waiting", Until([] { return !Mock().empty(); }));

	const TArray<uint8> Png = { 0x89, 0x50, 0x4E, 0x47, 0, 0, 0, 0, 0, 0, 0, 0 }, WebP = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P' }, Text = { 'h', 'e', 'l', 'l', 'o', ',', ' ', 'w', 'o', 'r', 'l', 'd' };
	Check("png", Narrow(Upload(Png).Value.Format) == "png" && Engine::Sent.back().find("\nContent-Type: image/png\n") != string::npos);
	Check("webp", Narrow(Upload(WebP).Value.Format) == "webp" && Engine::Sent.back().find("\nContent-Type: image/webp\n") != string::npos);
	Check("not a picture", Upload(Text).Code() == "not_an_image");

	// What can't be captured is answered, leaves no file, and the next one works.
	Mock();
	Engine::Files.clear();
	Check("no bytes", Upload({}).Code() == "not_an_image" && Mock().empty());
	Engine::bReadable = false;
	Check("a frame that can't be read", Shot().Code() == "not_an_image");
	Engine::bReadable = true;
	Engine::Viewport.bHDR = true;
	Check("hdr", Shot().Code() == "not_an_image");
	Engine::Viewport.bHDR = false;
	GEngine->GameViewport = nullptr;
	Check("no viewport", Shot().Code() == "not_an_image");
	GEngine->GameViewport = &Engine::ViewportClient;
	Engine::Modules.clear();
	Check("not encoded", Shot().Code() == "not_an_image");
	Engine::Modules.push_back("ImageWrapper");
	Check("a picture before", Shot().Ok());
	Mock();
	Skip(3.0);
	Engine::bDrawing = false;
	const auto Minimised = Start<FSideQuestScreenshotResult>([](auto Done) { SideQuest->TakeScreenshot(Done); });
	Skip(4.0);
	Check("waits for a frame", Minimised->Times == 0);
	Skip(1.5);
	Check("but not forever", Minimised->Code() == "not_an_image");
	Engine::bDrawing = true;
	Play(0.01);
	Check("nothing sent, nothing on the disk", Mock().empty() && Engine::Files.empty() && Failures.size() == 8);
	Check("works again", Shot().Ok());
	Skip(6.0);
	Check("and leaves the engine's own alone", !UGameViewportClient::OnScreenshotCaptured().IsBound() && !FScreenshotRequest::OnScreenshotRequestProcessed().IsBound());
	FScreenshotRequest::RequestScreenshot(false);
	Skip(6.0);
	Check("which are files", Engine::Files == vector<string>{ "png" });

	Mock("{\"fail_next\":1}");
	Check("never sent twice", Shot().Code() == "http_503" && Mock().size() == 1);
}

// The game ends with calls on their way: they arrive, and nobody is told.
static void Quit()
{
	Launch("{\"delay\":0.05}");
	const auto Score = Start<FSideQuestScoreResult>([](auto Done) { SideQuest->SubmitScore(5, Done); });
	const auto Picture = Start<FSideQuestScreenshotResult>([](auto Done) { SideQuest->TakeScreenshot(Done); });
	const auto Sharing = StartProgress(Goal, 1), Waiting = StartProgress(Goal, 2);
	SideQuest->Deinitialize();
	Play(0.2);
	Check("nobody is told", Score->Times + Picture->Times + Sharing->Times + Waiting->Times == 0 && Failures.empty());
	Check("but it arrives", Mock().size() == 2 && !UGameViewportClient::OnScreenshotCaptured().IsBound());

	Launch("{\"fail_next\":9}");
	const auto Retried = Start<FSideQuestMe>([](auto Done) { SideQuest->GetMe(Done); });
	Until([] { return FTSTicker::GetCoreTicker().Num() > 0; });
	SideQuest->Deinitialize();
	Play(0.5);
	Check("and nothing is tried again", Retried->Times == 0 && Mock().size() == 1);

	// The picture is being encoded, or the object is gone altogether.
	Launch("{}");
	const auto Encoding = Start<FSideQuestScreenshotResult>([](auto Done) { SideQuest->TakeScreenshot(Done); });
	Engine::Draw();
	SideQuest->Deinitialize();
	Play(0.05);
	Check("nor sent when it was still being encoded", Encoding->Times == 0 && Mock().empty());
	Launch("{\"delay\":0.05}");
	const auto Gone = Start<FSideQuestMe>([](auto Done) { SideQuest->GetMe(Done); });
	SideQuest->TakeScreenshot();
	Engine::Draw();
	SideQuest->Deinitialize();
	delete SideQuest;
	Game.Subsystem = SideQuest = nullptr;
	Play(0.1);
	Check("collected", Gone->Times == 0);
}

template <typename NodeType, typename F>
static string Pin(NodeType* Node, F Read)
{
	string Result;
	Node->OnSuccess.AddLambda([&](const auto& Value, const FSideQuestError& Error) { check(Error.IsOk()); Result += "success " + Read(Value); });
	Node->OnFailure.AddLambda([&](const auto&, const FSideQuestError& Error) { Result += "failure " + Narrow(Error.Code); });
	Node->Activate();
	Until([&] { return !Result.empty(); });
	return Result + (Node->bRegistered && Node->bReadyToDestroy ? "" : " (kept)");
}

static void Nodes()
{
	const auto Same = [](const FSideQuestAchievementResult& Result) { return std::to_string(Result.Progress) + (Result.bUnlocked ? " unlocked" : ""); };
	Launch("{}");
	Check("score node", Pin(USideQuestSubmitScore::SubmitScore(&Game, 900, TEXT("{\"a\":1}"), TEXT(""), TEXT("Skyline")), [](const auto& Result) { return std::to_string(Result.RankIn(ESideQuestPeriod::Day)); }) == "success 1");
	Check("leaderboard node", Pin(USideQuestGetLeaderboard::GetLeaderboard(&Game, ESideQuestPeriod::All, 3, 0), [](const auto& Result) { return Narrow(Result.Me.Detail) + Narrow(Result.Me.MetadataJson); }) == "success Skyline{\"a\":1}");
	Check("its pins", Mock().back() == "GET /leaderboards/" + Board + "?limit=3&period=all");
	Check("leaderboards node", Pin(USideQuestGetLeaderboards::GetLeaderboards(&Game), [](const auto& Result) { return std::to_string(Result.Num()); }) == "success 1");
	Check("progress node", Pin(USideQuestAchievementAction::SetAchievementProgress(&Game, Wide(Goal), 12), Same) == "success 12");
	Check("unlock node", Pin(USideQuestAchievementAction::UnlockAchievement(&Game, Wide(Plain), false), Same) == "success 0 unlocked" && Engine::Sent.back().ends_with("{\"notify\":false}"));
	Check("from memory", Pin(USideQuestAchievementAction::UnlockAchievement(&Game, Wide(Plain)), Same) == "success 0 unlocked");
	Check("achievements node", Pin(USideQuestGetAchievements::GetAchievements(&Game), [](const auto& Result) { return std::to_string(Result.Num()); }) == "success 2");
	Check("screenshot node", Pin(USideQuestTakeScreenshot::TakeScreenshot(&Game, 50, false), [](const auto& Result) { return Narrow(Result.Format); }) == "success jpg" && Engine::LastImage.find(" q50 ") != string::npos && Engine::LastFrame == "without the UI");
	Check("me node", Pin(USideQuestGetMe::GetMe(&Game), [](const auto& Result) { return Narrow(Result.PlayerName); }) == "success Reese");
	Check("a node that fails", Pin(USideQuestAchievementAction::UnlockAchievement(&Game, TEXT("nope")), Same) == "failure not_found");
	SideQuest->Configure(FSideQuestSettings());
	Check("away from a station", Pin(USideQuestGetMe::GetMe(&Game), [](const auto&) { return string(); }) == "failure unavailable");
	const auto Nothing = [](const auto&) { return string(); };
	// Collected before the answer.
	SideQuest->Configure(Settings());
	Mock("{\"delay\":0.02}");
	USideQuestGetMe::GetMe(&Game)->Activate();
	Engine::Objects.clear();
	Until([] { return !Mock().empty(); });
	Play(0.05);
	Game.Subsystem = nullptr;
	Check("without the plugin's object", Pin(USideQuestSubmitScore::SubmitScore(&Game, 1, FString(), FString(), FString()), Nothing) == "failure unavailable" && Pin(USideQuestGetLeaderboard::GetLeaderboard(&Game, ESideQuestPeriod::All), Nothing) == "failure unavailable"
		&& Pin(USideQuestGetLeaderboards::GetLeaderboards(&Game), Nothing) == "failure unavailable" && Pin(USideQuestAchievementAction::UnlockAchievement(&Game, FString()), Nothing) == "failure unavailable" && Pin(USideQuestGetAchievements::GetAchievements(&Game), Nothing) == "failure unavailable"
		&& Pin(USideQuestTakeScreenshot::TakeScreenshot(&Game), Nothing) == "failure unavailable" && Pin(USideQuestGetMe::GetMe(&Game), Nothing) == "failure unavailable");
	Game.Subsystem = SideQuest;
}

static string Format(double Score, bool bTime, int32 Decimals, const string& Unit = "")
{
	FSideQuestLeaderboard Leaderboard;
	Leaderboard.bIsTime = bTime;
	Leaderboard.Decimals = Decimals;
	Leaderboard.Unit = Wide(Unit);
	return Narrow(USideQuestSubsystem::FormatScore(Score, Leaderboard));
}

static void Formats()
{
	Check("number", Format(1234567.891, false, 1, " pts ") == "1,234,567.9 pts" && Format(-1500, false, 0) == "-1,500" && Format(999, false, 0) == "999" && Format(1000, false, 3) == "1,000.000" && Format(5, false, -1) == "5" && Format(0.05, false, 9) == "0.050");
	Check("rounding", Format(2.5, false, 0) == "3" && Format(0.5, false, 0) == "1" && Format(1.005, false, 2) == "1.01" && Format(1.0049999999999997, false, 2) == "1.00" && Format(9.996, false, 2) == "10.00" && Format(999.9996, false, 3) == "1,000.000" && Format(0.29, false, 2) == "0.29");
	Check("very large numbers", Format(4503599627370497, false, 0) == "4,503,599,627,370,497" && Format(9007199254740991, false, 3) == "9,007,199,254,740,991.000" && Format(4000000000000000.5, false, 3) == "4,000,000,000,000,000.500" && Format(4000000000000000.5, false, 0) == "4,000,000,000,000,001"
		&& Format(1e300, false, 0) == "9,007,199,254,740,991" && !Format(NAN, false, 0).empty() && !Format(-INFINITY, true, 3).empty());
	Check("time", Format(62345, true, 3) == "1:02.345" && Format(59999.9, true, 1) == "0:59.9" && Format(3723400, true, 1) == "1:02:03.4" && Format(0, true, 0) == "0:00" && Format(-1500, true, 2) == "-0:01.50" && Format(9e15, true, 0) == "2500000000:00:00");
}

/** Compares scores with how the website shows them: "score|format|decimals|unit|expected" lines. */
static void Compare(const char* Path)
{
	std::ifstream File(Path);
	int Lines = 0, Different = 0;
	for (string Line; std::getline(File, Line); ++Lines)
	{
		vector<string> Parts(1);
		for (const char Character : Line) if (Character == '|') Parts.emplace_back(); else Parts.back() += Character;
		const string Shown = Format(std::strtod(Parts[0].c_str(), nullptr), Parts[1] == "time", std::atoi(Parts[2].c_str()), Parts[3]);
		if (Shown != Parts[4] && ++Different <= 40) std::cout << Line << " -> " << Shown << std::endl;
	}
	std::cout << Lines << " scores, " << Different << " different" << std::endl;
}

int main(int Count, char** Arguments)
{
	check(!Url.empty() || !"MOCK_API_URL is not set: run Tests/run.sh");
	curl_global_init(CURL_GLOBAL_DEFAULT);
	Engine::ViewportClient.Viewport = &Engine::Viewport;
	Engine::Instance.GameViewport = &Engine::ViewportClient;
	GEngine = &Engine::Instance;
	if (Count > 1)
	{
		Compare(Arguments[1]);
		return 0;
	}
	for (const auto Test : { Environment, EveryCall, Errors, Timeouts, EveryFrame, Refusals, OddAnswers, Screenshots, Quit, Nodes, Formats }) Test();
	delete SideQuest;
	for (std::thread& Thread : Engine::Threads) Thread.join();
	Engine::GameThread.clear();
	std::cout << Checked << " checks, " << Failed << " failed" << std::endl;
	return Failed == 0 ? 0 : 1;
}
