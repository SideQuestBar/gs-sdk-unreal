// A stand-in for the parts of Unreal Engine the plugin uses, with the engine's
// names and signatures, so that its code runs without the engine. Every engine
// header it includes is this file (see run.sh).
#pragma once

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using int32 = int;
using int64 = long long;
using uint8 = unsigned char;
using uint32 = unsigned int;
using ANSICHAR = char;
using TCHAR = char16_t;

#define TEXT_PASTE(x) u##x
#define TEXT(x) TEXT_PASTE(x)
#define MAX_int32 ((int32)0x7fffffff)
#define MAX_int64 ((int64)0x7fffffffffffffffll)
#define check(Condition) ((Condition) ? void() : (std::fprintf(stderr, "check failed: %s (%s:%d)\n", #Condition, __FILE__, __LINE__), std::abort()))

// What the header tool reads. The compiler sees nothing.
#define UCLASS(...)
#define USTRUCT(...)
#define UENUM(...)
#define UPROPERTY(...)
#define UFUNCTION(...)
#define UMETA(...)
#define GENERATED_BODY()
#define SIDEQUEST_API
#define IMPLEMENT_MODULE(Class, Name)

template <typename T>
constexpr std::remove_reference_t<T>&& MoveTemp(T&& Value)
{
	static_assert(std::is_lvalue_reference_v<T> && !std::is_const_v<std::remove_reference_t<T>>, "MoveTemp takes an lvalue that isn't const");
	return static_cast<std::remove_reference_t<T>&&>(Value);
}

// --- Containers ----------------------------------------------------------------

struct FDefaultAllocator { using SizeType = int32; };
struct FDefaultAllocator64 { using SizeType = int64; };

template <typename T, typename Allocator = FDefaultAllocator>
class TArray
{
public:
	using SizeType = typename Allocator::SizeType;

	TArray() = default;
	TArray(std::initializer_list<T> List) : Items(List) {}
	TArray(const T* Pointer, SizeType Count) : Items(Pointer, Pointer + Count) {}

	SizeType Num() const { return static_cast<SizeType>(Items.size()); }
	SizeType Add(const T& Item) { Items.push_back(Item); return Num() - 1; }
	SizeType Add(T&& Item) { Items.push_back(std::move(Item)); return Num() - 1; }
	T& AddDefaulted_GetRef() { return Items.emplace_back(); }
	void Append(const T* Pointer, SizeType Count) { Items.insert(Items.end(), Pointer, Pointer + Count); }
	bool Contains(const T& Item) const { return std::find(Items.begin(), Items.end(), Item) != Items.end(); }
	T* GetData() { return Items.data(); }
	const T* GetData() const { return Items.data(); }
	T& operator[](SizeType Index) { check(Index >= 0 && Index < Num()); return Items[static_cast<size_t>(Index)]; }
	const T& operator[](SizeType Index) const { check(Index >= 0 && Index < Num()); return Items[static_cast<size_t>(Index)]; }
	auto begin() { return Items.begin(); }
	auto end() { return Items.end(); }
	auto begin() const { return Items.begin(); }
	auto end() const { return Items.end(); }

private:
	std::vector<T> Items;
};

template <typename T>
using TArray64 = TArray<T, FDefaultAllocator64>;

/** Like the engine's, an Add moves what the references into it point to. */
template <typename K, typename V>
class TMap
{
public:
	V* Find(const K& Key)
	{
		for (auto& [Name, Value] : Pairs) if (Name == Key) return &Value;
		return nullptr;
	}
	const V* Find(const K& Key) const { return const_cast<TMap*>(this)->Find(Key); }
	V FindRef(const K& Key) const { const V* Value = Find(Key); return Value ? *Value : V(); }
	bool Contains(const K& Key) const { return Find(Key) != nullptr; }
	V& FindOrAdd(const K& Key) { V* Value = Find(Key); return Value ? *Value : Add(Key, V()); }
	V& Add(const K& Key, const V& Value)
	{
		if (V* Found = Find(Key)) return *Found = Value;
		Pairs.reserve(Pairs.size() + 1);
		return Pairs.emplace_back(Key, Value).second;
	}
	int32 Num() const { return static_cast<int32>(Pairs.size()); }
	void Reset() { Pairs.clear(); }
	auto begin() const { return Pairs.begin(); }
	auto end() const { return Pairs.end(); }

private:
	std::vector<std::pair<K, V>> Pairs;
};

template <typename T>
class TOptional
{
public:
	TOptional() = default;
	TOptional& operator=(const T& InValue) { Value = InValue; return *this; }
	bool IsSet() const { return Value.has_value(); }
	const T& GetValue() const { check(IsSet()); return *Value; }
	T* operator->() { check(IsSet()); return &*Value; }
	const T* operator->() const { check(IsSet()); return &*Value; }

private:
	std::optional<T> Value;
};

// --- Strings -------------------------------------------------------------------

namespace ESearchCase
{
	enum Type { CaseSensitive, IgnoreCase };
}

class FString
{
public:
	FString() = default;
	FString(const TCHAR* In) : Text(In ? In : u"") {}
	explicit FString(std::u16string In) : Text(std::move(In)) {}

	const TCHAR* operator*() const { return Text.c_str(); }
	TCHAR operator[](int32 Index) const { check(Index >= 0 && Index < Len()); return Text[static_cast<size_t>(Index)]; }
	int32 Len() const { return static_cast<int32>(Text.size()); }
	bool IsEmpty() const { return Text.empty(); }

	FString& operator+=(const FString& Other) { Text += Other.Text; return *this; }
	friend FString operator+(const FString& A, const FString& B) { return FString(A.Text + B.Text); }
	friend FString operator+(const FString& A, const TCHAR* B) { return FString(A.Text + B); }
	friend FString operator+(const TCHAR* A, const FString& B) { return FString(A + B.Text); }
	// The engine's ignore case too.
	friend bool operator==(const FString& A, const FString& B) { return Lower(A.Text) == Lower(B.Text); }
	friend bool operator==(const FString& A, const TCHAR* B) { return A == FString(B); }

	bool StartsWith(const TCHAR* Prefix, ESearchCase::Type Case = ESearchCase::IgnoreCase) const { return Is(Text.substr(0, FString(Prefix).Text.size()), Prefix, Case); }
	bool EndsWith(const TCHAR* Suffix, ESearchCase::Type Case = ESearchCase::IgnoreCase) const
	{
		const size_t Length = FString(Suffix).Text.size();
		return Length <= Text.size() && Is(Text.substr(Text.size() - Length), Suffix, Case);
	}
	void LeftChopInline(int32 Count) { Text.resize(static_cast<size_t>(std::max(0, Len() - Count))); }
	FString LeftChop(int32 Count) const { FString Result = *this; Result.LeftChopInline(Count); return Result; }
	FString RightChop(int32 Count) const { return FString(Text.substr(static_cast<size_t>(std::clamp(Count, 0, Len())))); }
	void InsertAt(int32 Index, TCHAR Character) { check(Index >= 0 && Index <= Len()); Text.insert(static_cast<size_t>(Index), 1, Character); }
	FString TrimStartAndEnd() const
	{
		const size_t Start = Text.find_first_not_of(u" \t\r\n");
		return Start == std::u16string::npos ? FString() : FString(Text.substr(Start, Text.find_last_not_of(u" \t\r\n") - Start + 1));
	}
	FString Replace(const TCHAR* From, const TCHAR* To, ESearchCase::Type = ESearchCase::IgnoreCase) const
	{
		const std::u16string Old = From, New = To;
		std::u16string Result = Text;
		for (size_t At = 0; (At = Result.find(Old, At)) != std::u16string::npos; At += New.size()) Result.replace(At, Old.size(), New);
		return FString(Result);
	}
	int32 ParseIntoArray(TArray<FString>& Out, const TCHAR* Delimiter, bool bCullEmpty = true) const
	{
		const std::u16string Mark = Delimiter;
		for (size_t Start = 0, End; Start <= Text.size(); Start = End + Mark.size())
		{
			End = std::min(Text.find(Mark, Start), Text.size());
			if (End > Start || !bCullEmpty) Out.Add(FString(Text.substr(Start, End - Start)));
		}
		return Out.Num();
	}

	/** Takes a literal, and only what C's varargs do: an FString has to be dereferenced. */
	template <size_t Length, typename... Types>
	static FString Printf(const TCHAR (&Format)[Length], Types... Args)
	{
		static_assert(((std::is_arithmetic_v<Types> || std::is_same_v<Types, const TCHAR*>) && ...), "An argument Printf can't take");
		return Print(Format, { FArgument(Args)... });
	}

private:
	using FArgument = std::variant<int32, int64, double, const TCHAR*>;
	static FString Print(const std::u16string& Format, const std::vector<FArgument>& Arguments);
	static std::u16string Lower(std::u16string In)
	{
		for (TCHAR& Character : In) if (Character >= u'A' && Character <= u'Z') Character += 32;
		return In;
	}
	static bool Is(const std::u16string& A, const TCHAR* B, ESearchCase::Type Case) { return Case == ESearchCase::CaseSensitive ? A == B : Lower(A) == Lower(B); }

	std::u16string Text;
};

using FStringView = FString;

class FName
{
public:
	FName(const TCHAR* In) : Text(In) {}
	FString ToString() const { return Text; }

private:
	FString Text;
};

class FTCHARToUTF8
{
public:
	explicit FTCHARToUTF8(const TCHAR* In)
	{
		for (; *In; ++In)
		{
			uint32 Code = *In;
			if (Code >= 0xD800 && Code < 0xDC00 && In[1] >= 0xDC00 && In[1] < 0xE000) Code = 0x10000 + ((Code - 0xD800) << 10) + (*++In - 0xDC00u);
			if (Code < 0x80) { Bytes += static_cast<char>(Code); continue; }
			const int32 More = Code < 0x800 ? 1 : Code < 0x10000 ? 2 : 3;
			Bytes += static_cast<char>((0xFF00 >> (More + 1) & 0xFF) | (Code >> (6 * More)));
			for (int32 Left = More - 1; Left >= 0; --Left) Bytes += static_cast<char>(0x80 | (Code >> (6 * Left) & 0x3F));
		}
	}
	const ANSICHAR* Get() const { return Bytes.c_str(); }
	int32 Length() const { return static_cast<int32>(Bytes.size()); }

private:
	std::string Bytes;
};

class FUTF8ToTCHAR
{
public:
	explicit FUTF8ToTCHAR(const ANSICHAR* In)
	{
		while (*In)
		{
			const uint8 First = static_cast<uint8>(*In++);
			const int32 More = First < 0x80 ? 0 : First < 0xE0 ? 1 : First < 0xF0 ? 2 : 3;
			uint32 Code = More == 0 ? First : First & (0x3F >> More);
			for (int32 Left = More; Left > 0 && *In; --Left) Code = Code << 6 | (static_cast<uint8>(*In++) & 0x3F);
			if (Code < 0x10000) { Text += static_cast<TCHAR>(Code); continue; }
			Text += static_cast<TCHAR>(0xD800 + ((Code - 0x10000) >> 10));
			Text += static_cast<TCHAR>(0xDC00 + ((Code - 0x10000) & 0x3FF));
		}
	}
	const TCHAR* Get() const { return Text.c_str(); }

private:
	std::u16string Text;
};

#define TCHAR_TO_UTF8(String) FTCHARToUTF8(String).Get()
#define UTF8_TO_TCHAR(String) FUTF8ToTCHAR(String).Get()

/** Stops on an argument that doesn't fit its format, which the engine prints as garbage. */
inline FString FString::Print(const std::u16string& Format, const std::vector<FArgument>& Arguments)
{
	FString Result;
	size_t Next = 0;
	for (size_t At = 0; At < Format.size(); ++At)
	{
		if (Format[At] != u'%') { Result.Text += Format[At]; continue; }
		const size_t End = Format.find_first_of(u"sdgf", At);
		check(End != std::u16string::npos && Next < Arguments.size());
		std::string Spec;
		for (; At <= End; ++At) Spec += static_cast<char>(Format[At]);
		--At;
		const FArgument& Argument = Arguments[Next++];
		char Buffer[512];
		if (Spec.back() == 's') { check(Spec == "%s"); Result.Text += std::get<const TCHAR*>(Argument); continue; }
		if (Spec.back() != 'd') std::snprintf(Buffer, sizeof Buffer, Spec.c_str(), std::get<double>(Argument));
		else if (Spec.find("ll") != std::string::npos) std::snprintf(Buffer, sizeof Buffer, Spec.c_str(), std::get<int64>(Argument));
		else std::snprintf(Buffer, sizeof Buffer, Spec.c_str(), std::get<int32>(Argument));
		Result += FString(UTF8_TO_TCHAR(Buffer));
	}
	check(Next == Arguments.size());
	return Result;
}

struct FCString
{
	static int32 Atoi(const TCHAR* String) { return std::atoi(TCHAR_TO_UTF8(String)); }
};

enum class EBase64Mode { Standard, UrlSafe };

struct FBase64
{
	/** Strict: nothing but the standard alphabet, and the padding. */
	static bool Decode(const FString& Source, TArray<uint8>& Dest, EBase64Mode = EBase64Mode::Standard)
	{
		const std::string Text = TCHAR_TO_UTF8(*Source), Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		if (Text.size() % 4 != 0) return false;
		uint32 Bits = 0;
		int32 Count = 0;
		for (size_t At = 0; At < Text.size(); ++At)
		{
			if (Text[At] == '=') { if (Text.size() - At > 2) return false; break; }
			const size_t Value = Alphabet.find(Text[At]);
			if (Value == std::string::npos) return false;
			Bits = Bits << 6 | static_cast<uint32>(Value);
			if ((Count += 6) >= 8) Dest.Add(static_cast<uint8>(Bits >> (Count -= 8)));
		}
		return true;
	}
};

struct FMath
{
	template <typename T> static T Abs(T A) { return A < 0 ? -A : A; }
	template <typename T> static T Max(T A, T B) { return A > B ? A : B; }
	template <typename T> static T Min(T A, T B) { return A <= B ? A : B; }
	template <typename T> static T Clamp(T X, T Low, T High) { return Max(Min(X, High), Low); }
	static double Frac(double Value) { return Value - std::floor(Value); }
	static float Pow(float A, float B) { return std::pow(A, B); }
	static bool IsFinite(double A) { return std::isfinite(A); }
};

// --- Pointers, functions, delegates ----------------------------------------------

enum class ESPMode { NotThreadSafe, ThreadSafe };

template <typename T, ESPMode Mode = ESPMode::ThreadSafe>
class TSharedRef
{
public:
	explicit TSharedRef(std::shared_ptr<T> In) : Pointer(std::move(In)) { check(Pointer); }
	template <typename U, typename = std::enable_if_t<std::is_convertible_v<U*, T*>>>
	TSharedRef(const TSharedRef<U, Mode>& Other) : Pointer(Other.Pointer) {}
	T* operator->() const { return Pointer.get(); }
	T& operator*() const { return *Pointer; }

	std::shared_ptr<T> Pointer;
};

template <typename T, ESPMode Mode = ESPMode::ThreadSafe>
class TSharedPtr
{
public:
	TSharedPtr(std::nullptr_t = nullptr) {}
	explicit TSharedPtr(std::shared_ptr<T> In) : Pointer(std::move(In)) {}
	template <typename U, typename = std::enable_if_t<std::is_convertible_v<U*, T*>>>
	TSharedPtr(const TSharedRef<U, Mode>& Other) : Pointer(Other.Pointer) {}
	bool IsValid() const { return Pointer != nullptr; }
	void Reset() { Pointer.reset(); }
	TSharedRef<T, Mode> ToSharedRef() const { return TSharedRef<T, Mode>(Pointer); }
	T* operator->() const { check(Pointer); return Pointer.get(); }

	std::shared_ptr<T> Pointer;
};

template <typename T, typename... Types>
TSharedRef<T> MakeShared(Types&&... Args) { return TSharedRef<T>(std::make_shared<T>(std::forward<Types>(Args)...)); }

template <typename Signature>
class TFunction;

template <typename R, typename... Types>
class TFunction<R(Types...)>
{
public:
	TFunction(std::nullptr_t = nullptr) {}
	template <typename F, typename = std::enable_if_t<!std::is_same_v<std::decay_t<F>, TFunction> && std::is_invocable_r_v<R, F&, Types...>>>
	TFunction(F&& Functor) : Call(std::forward<F>(Functor)) {}
	TFunction(const TFunction&) = default;
	TFunction(TFunction&& Other) noexcept : Call(std::move(Other.Call)) { Other.Call = nullptr; }
	TFunction& operator=(const TFunction&) = default;
	TFunction& operator=(TFunction&& Other) noexcept { Call = std::move(Other.Call); Other.Call = nullptr; return *this; }
	explicit operator bool() const { return static_cast<bool>(Call); }
	R operator()(Types... Args) const { check(Call); return Call(std::forward<Types>(Args)...); }

private:
	std::function<R(Types...)> Call;
};

template <typename Signature>
using TUniqueFunction = TFunction<Signature>;

class UObject
{
public:
	virtual ~UObject() = default;
	std::shared_ptr<int> Life = std::make_shared<int>();
};

template <typename T>
class TWeakObjectPtr
{
public:
	TWeakObjectPtr(T* In = nullptr) : Pointer(In), Life(In ? In->Life : nullptr) {}
	T* Get() const { return Life.expired() ? nullptr : Pointer; }

private:
	T* Pointer;
	std::weak_ptr<int> Life;
};

template <typename T>
T* NewObject();

struct FDelegateHandle
{
	uint32 Id = 0;
	bool IsValid() const { return Id != 0; }
	void Reset() { Id = 0; }
	friend bool operator==(const FDelegateHandle& A, const FDelegateHandle& B) { return A.Id == B.Id; }
};

template <typename Signature>
class TDelegate;

template <typename R, typename... Types>
class TDelegate<R(Types...)>
{
public:
	template <typename T, typename F>
	static TDelegate CreateWeakLambda(T* Object, F&& Functor) { TDelegate Result; Result.BindWeakLambda(Object, std::forward<F>(Functor)); return Result; }
	template <typename T, typename F>
	void BindWeakLambda(T* Object, F&& Functor) { Life = Object->Life; Call = std::forward<F>(Functor); }
	void Unbind() { Call = nullptr; Life.reset(); }
	bool IsBound() const { return Call && !Life.expired(); }
	R Execute(Types... Args) const { check(IsBound()); return Call(std::forward<Types>(Args)...); }

private:
	std::function<R(Types...)> Call;
	std::weak_ptr<int> Life;
};

template <typename Signature>
class TMulticastDelegate;

template <typename... Types>
class TMulticastDelegate<void(Types...)>
{
public:
	template <typename T>
	FDelegateHandle AddUObject(T* Object, void (T::*Function)(Types...))
	{
		static uint32 Last = 0;
		return Add({ { ++Last }, [Weak = TWeakObjectPtr<T>(Object), Function](Types... Args) { if (T* Self = Weak.Get()) (Self->*Function)(Args...); } });
	}
	bool Remove(FDelegateHandle Handle) { return std::erase_if(Listeners, [Handle](const FListener& Each) { return Each.Handle == Handle; }) > 0; }
	bool IsBound() const { return !Listeners.empty(); }
	void Broadcast(Types... Args) const
	{
		// One that is removed on the way isn't called any more.
		for (const FListener& Each : std::vector<FListener>(Listeners))
			if (std::any_of(Listeners.begin(), Listeners.end(), [&Each](const FListener& Left) { return Left.Handle == Each.Handle; })) Each.Call(Args...);
	}

private:
	struct FListener { FDelegateHandle Handle; std::function<void(Types...)> Call; };
	FDelegateHandle Add(FListener Listener) { Listeners.push_back(Listener); return Listener.Handle; }
	std::vector<FListener> Listeners;
};

/** The events of Blueprints. AddLambda is the tests' own: the engine binds UFUNCTIONs. */
template <typename... Types>
class TDynamicMulticastDelegate
{
public:
	void AddLambda(std::function<void(Types...)> Call) { Listeners.push_back(std::move(Call)); }
	void Broadcast(Types... Args) const { for (const auto& Call : std::vector(Listeners)) Call(Args...); }

private:
	std::vector<std::function<void(Types...)>> Listeners;
};

#define DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(Name, Type1, Name1) class Name : public TDynamicMulticastDelegate<Type1> {}
#define DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(Name, Type1, Name1, Type2, Name2) class Name : public TDynamicMulticastDelegate<Type1, Type2> {}

// --- The game's loop -----------------------------------------------------------

namespace Engine
{
	inline std::mutex Lock;
	inline std::vector<std::function<void()>> GameThread;
	inline std::vector<std::thread> Threads;
	inline const std::thread::id GameThreadId = std::this_thread::get_id();
	inline double Skipped = 0.0;
	inline std::vector<std::string> Logged;

	inline void OnGameThread(std::function<void()> Task) { std::lock_guard Guard(Lock); GameThread.push_back(std::move(Task)); }
	inline void OnWorker(std::function<void()> Task) { Threads.emplace_back(std::move(Task)); }
	inline std::string Narrow(const FString& Text) { return TCHAR_TO_UTF8(*Text); }
}

#define DEFINE_LOG_CATEGORY_STATIC(Name, Default, Compiled) static const char* const Name = #Name
#define UE_LOG(Category, Verbosity, Format, ...) Engine::Logged.push_back(std::string(Category) + ": " #Verbosity ": " + Engine::Narrow(FString::Printf(Format __VA_OPT__(, ) __VA_ARGS__)))

struct FPlatformTime
{
	static double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count() + Engine::Skipped; }
};

struct FPlatformMisc
{
	static FString GetEnvironmentVariable(const TCHAR* Name) { const char* Value = std::getenv(TCHAR_TO_UTF8(Name)); return UTF8_TO_TCHAR(Value ? Value : ""); }
};

namespace ENamedThreads
{
	enum Type { GameThread, AnyBackgroundThreadNormalTask };
}

inline void AsyncTask(ENamedThreads::Type Thread, TUniqueFunction<void()> Function)
{
	Thread == ENamedThreads::GameThread ? Engine::OnGameThread(Function) : Engine::OnWorker(Function);
}

using FTickerDelegate = TDelegate<bool(float)>;

class FTSTicker
{
public:
	static FTSTicker& GetCoreTicker() { static FTSTicker Ticker; return Ticker; }
	void AddTicker(const FTickerDelegate& Delegate, float Delay = 0.0f) { Waiting.push_back({ Delegate, Delay, FPlatformTime::Seconds() + Delay }); }
	void Tick()
	{
		const double Now = FPlatformTime::Seconds();
		std::vector<FElement> Due;
		std::erase_if(Waiting, [&](const FElement& Each) { if (Each.At > Now) return false; Due.push_back(Each); return true; });
		for (const FElement& Each : Due) if (Each.Delegate.IsBound() && Each.Delegate.Execute(Each.Delay)) AddTicker(Each.Delegate, Each.Delay);
	}
	/** Those that will still be called. */
	size_t Num() const { return static_cast<size_t>(std::count_if(Waiting.begin(), Waiting.end(), [](const FElement& Each) { return Each.Delegate.IsBound(); })); }

private:
	struct FElement { FTickerDelegate Delegate; float Delay; double At; };
	std::vector<FElement> Waiting;
};

struct FDateTime
{
	FDateTime() = default;
	FDateTime(int64 InTicks) : Ticks(InTicks) {}
	int64 GetTicks() const { return Ticks; }
	static bool ParseIso8601(const TCHAR* String, FDateTime& Out)
	{
		int Year, Month, Day, Hour, Minute;
		double Second;
		if (std::sscanf(TCHAR_TO_UTF8(String), "%d-%d-%dT%d:%d:%lf", &Year, &Month, &Day, &Hour, &Minute, &Second) != 6) return false;
		const auto Days = std::chrono::sys_days(std::chrono::year(Year) / Month / Day) - std::chrono::sys_days(std::chrono::year(1) / 1 / 1);
		Out.Ticks = ((Days.count() * 24LL + Hour) * 60 + Minute) * 600000000LL + std::llround(Second * 1e7);
		return true;
	}

private:
	int64 Ticks = 0;
};

// --- JSON ----------------------------------------------------------------------

enum class EJson { None, Null, String, Number, Boolean, Array, Object };

class FJsonObject;

class FJsonValue
{
public:
	EJson Type = EJson::Null;
	bool IsNull() const { return Type == EJson::Null; }
	const TSharedPtr<FJsonObject>& AsObject() const { return Object; }
	bool TryGetString(FString& Out) const { if (Type != EJson::String) return false; Out = Text; return true; }

	FString Text;
	double Number = 0.0;
	bool bFlag = false;
	TArray<TSharedPtr<FJsonValue>> Items;
	TSharedPtr<FJsonObject> Object;
};

class FJsonObject
{
public:
	TMap<FString, TSharedPtr<FJsonValue>> Values;

	TSharedPtr<FJsonValue> TryGetField(FStringView Name) const { return Values.FindRef(Name); }
	bool TryGetStringField(FStringView Name, FString& Out) const { const auto Value = Typed(Name, EJson::String); if (!Value) return false; Out = Value->Text; return true; }
	bool TryGetNumberField(FStringView Name, double& Out) const { const auto Value = Typed(Name, EJson::Number); if (!Value) return false; Out = Value->Number; return true; }
	bool TryGetBoolField(FStringView Name, bool& Out) const { const auto Value = Typed(Name, EJson::Boolean); if (!Value) return false; Out = Value->bFlag; return true; }
	bool TryGetArrayField(FStringView Name, const TArray<TSharedPtr<FJsonValue>>*& Out) const { const auto Value = Typed(Name, EJson::Array); if (!Value) return false; Out = &Value->Items; return true; }
	bool TryGetObjectField(FStringView Name, const TSharedPtr<FJsonObject>*& Out) const { const auto Value = Typed(Name, EJson::Object); if (!Value) return false; Out = &Value->Object; return true; }
	void SetField(FStringView Name, const TSharedPtr<FJsonValue>& Value) { Values.Add(Name, Value); }
	void SetStringField(FStringView Name, const FString& Text) { FJsonValue Value; Value.Type = EJson::String; Value.Text = Text; SetField(Name, MakeShared<FJsonValue>(Value)); }
	void SetNumberField(FStringView Name, double Number) { FJsonValue Value; Value.Type = EJson::Number; Value.Number = Number; SetField(Name, MakeShared<FJsonValue>(Value)); }
	void SetBoolField(FStringView Name, bool bFlag) { FJsonValue Value; Value.Type = EJson::Boolean; Value.bFlag = bFlag; SetField(Name, MakeShared<FJsonValue>(Value)); }

private:
	const FJsonValue* Typed(FStringView Name, EJson Type) const { const auto* Value = Values.Find(Name); return Value && (*Value)->Type == Type ? Value->Pointer.get() : nullptr; }
};

template <typename CharType>
class TJsonReader
{
public:
	explicit TJsonReader(const FString& In) : Text(In) {}
	bool ReadObject(TSharedPtr<FJsonObject>& Out)
	{
		FJsonValue Value;
		if (!Read(Value) || Peek() != 0) return false;
		// Like the engine's: a list is JSON too, but leaves no object.
		if (Value.Type == EJson::Object) Out = Value.Object;
		return Value.Type == EJson::Object || Value.Type == EJson::Array;
	}

private:
	TCHAR Peek()
	{
		while (At < Text.Len() && (Text[At] == u' ' || Text[At] == u'\t' || Text[At] == u'\r' || Text[At] == u'\n')) ++At;
		return At < Text.Len() ? Text[At] : u'\0';
	}
	bool Take(TCHAR Character) { if (Peek() != Character) return false; ++At; return true; }
	bool Word(const char* Name) { for (; *Name; ++Name, ++At) if (At >= Text.Len() || Text[At] != static_cast<TCHAR>(*Name)) return false; return true; }
	bool Read(FJsonValue& Out)
	{
		switch (Peek())
		{
		case u'{':
			++At;
			Out.Type = EJson::Object;
			Out.Object = MakeShared<FJsonObject>();
			if (Take(u'}')) return true;
			do
			{
				FString Name;
				FJsonValue Value;
				if (Peek() != u'"' || !ReadString(Name) || !Take(u':') || !Read(Value)) return false;
				Out.Object->SetField(Name, MakeShared<FJsonValue>(Value));
			}
			while (Take(u','));
			return Take(u'}');
		case u'[':
			++At;
			Out.Type = EJson::Array;
			if (Take(u']')) return true;
			do
			{
				FJsonValue Value;
				if (!Read(Value)) return false;
				Out.Items.Add(MakeShared<FJsonValue>(Value));
			}
			while (Take(u','));
			return Take(u']');
		case u'"': Out.Type = EJson::String; return ReadString(Out.Text);
		case u't': Out.Type = EJson::Boolean; Out.bFlag = true; return Word("true");
		case u'f': Out.Type = EJson::Boolean; return Word("false");
		case u'n': return Word("null");
		default:
			Out.Type = EJson::Number;
			std::string Digits;
			while (At < Text.Len() && Text[At] < 0x80 && std::string("+-.eE0123456789").find(static_cast<char>(Text[At])) != std::string::npos) Digits += static_cast<char>(Text[At++]);
			char* End = nullptr;
			Out.Number = std::strtod(Digits.c_str(), &End);
			return !Digits.empty() && Digits[0] != '+' && *End == 0;
		}
	}
	bool ReadString(FString& Out)
	{
		std::u16string Result;
		for (++At; At < Text.Len(); ++At)
		{
			TCHAR Character = Text[At];
			if (Character == u'"') { ++At; Out = FString(Result); return true; }
			if (Character == u'\\')
			{
				if (++At >= Text.Len()) return false;
				const size_t Escape = std::u16string(u"\"\\/bfnrtu").find(Text[At]);
				if (Escape == std::u16string::npos) return false;
				if (Escape < 8) Character = u"\"\\/\b\f\n\r\t"[Escape];
				else
				{
					if (At + 4 >= Text.Len()) return false;
					Character = static_cast<TCHAR>(std::strtoul(TCHAR_TO_UTF8(*Text.RightChop(At + 1).LeftChop(Text.Len() - At - 5)), nullptr, 16));
					At += 4;
				}
			}
			Result += Character;
		}
		return false;
	}

	FString Text;
	int32 At = 0;
};

template <typename CharType = TCHAR>
struct TJsonReaderFactory
{
	static TSharedRef<TJsonReader<CharType>> Create(const FString& Json) { return MakeShared<TJsonReader<CharType>>(Json); }
};

template <typename CharType>
struct TCondensedJsonPrintPolicy {};

template <typename CharType, typename PrintPolicy>
class TJsonWriter
{
public:
	explicit TJsonWriter(FString* InOut) : Out(InOut) {}
	void Write(const FJsonObject& Object)
	{
		const TCHAR* Before = u"{";
		for (const auto& [Name, Value] : Object.Values) { *Out += Before; WriteString(Name); *Out += u":"; Write(*Value.Pointer); Before = u","; }
		*Out += Object.Values.Num() ? u"}" : u"{}";
	}

private:
	void Write(const FJsonValue& Value)
	{
		const TCHAR* Before = u"[";
		switch (Value.Type)
		{
		case EJson::Object: Write(*Value.Object.Pointer); break;
		case EJson::Array:
			for (const TSharedPtr<FJsonValue>& Item : Value.Items) { *Out += Before; Write(*Item.Pointer); Before = u","; }
			*Out += Value.Items.Num() ? u"]" : u"[]";
			break;
		case EJson::String: WriteString(Value.Text); break;
		case EJson::Number: *Out += FString::Printf(TEXT("%.17g"), Value.Number); break;
		case EJson::Boolean: *Out += Value.bFlag ? u"true" : u"false"; break;
		default: *Out += u"null";
		}
	}
	void WriteString(const FString& Text)
	{
		std::u16string Result = u"\"";
		for (int32 At = 0; At < Text.Len(); ++At)
		{
			if (Text[At] == u'"' || Text[At] == u'\\') (Result += u'\\') += Text[At];
			else if (Text[At] >= u' ') Result += Text[At];
			else Result += *FString::Printf(TEXT("\\u%04d"), Text[At] / 16 * 10 + Text[At] % 16);
		}
		*Out += FString(Result + u"\"");
	}

	FString* Out;
};

template <typename CharType, typename PrintPolicy>
struct TJsonWriterFactory
{
	static TSharedRef<TJsonWriter<CharType, PrintPolicy>> Create(FString* Out, int32 = 0) { return MakeShared<TJsonWriter<CharType, PrintPolicy>>(Out); }
};

struct FJsonSerializer
{
	template <typename CharType>
	static bool Deserialize(const TSharedRef<TJsonReader<CharType>>& Reader, TSharedPtr<FJsonObject>& Out) { return Reader->ReadObject(Out); }
	template <typename CharType, typename PrintPolicy>
	static bool Serialize(const TSharedRef<FJsonObject>& Object, const TSharedRef<TJsonWriter<CharType, PrintPolicy>>& Writer, bool = true) { Writer->Write(*Object); return true; }
};

// --- HTTP ----------------------------------------------------------------------

class IHttpResponse
{
public:
	int32 GetResponseCode() const { return Status; }
	FString GetContentAsString() const { return UTF8_TO_TCHAR(Body.c_str()); }

	int32 Status = 0;
	std::string Body;
};

class IHttpRequest;
using FHttpRequestPtr = TSharedPtr<IHttpRequest, ESPMode::ThreadSafe>;
using FHttpResponsePtr = TSharedPtr<IHttpResponse, ESPMode::ThreadSafe>;
using FHttpRequestCompleteDelegate = TDelegate<void(FHttpRequestPtr, FHttpResponsePtr, bool)>;

namespace Engine
{
	/** What becomes of a request that can't start: its delegate is called at once, never, or later. */
	enum class ERefusal { AtOnce, Quiet, Later };
	inline ERefusal Refusal = ERefusal::AtOnce;
	inline std::vector<std::string> Sent;
}

class IHttpRequest : public std::enable_shared_from_this<IHttpRequest>
{
public:
	void SetURL(const FString& In) { Url = Engine::Narrow(In); }
	void SetVerb(const FString& In) { Verb = Engine::Narrow(In); }
	void SetHeader(const FString& Name, const FString& Value) { Headers.push_back(Engine::Narrow(Name) + ": " + Engine::Narrow(Value)); }
	void SetContent(const TArray<uint8>& Payload) { Body.assign(reinterpret_cast<const char*>(Payload.GetData()), static_cast<size_t>(Payload.Num())); }
	void SetTimeout(float Seconds) { Timeout = Seconds; }
	FHttpRequestCompleteDelegate& OnProcessRequestComplete() { return Complete; }
	bool ProcessRequest()
	{
		const std::shared_ptr<IHttpRequest> Self = shared_from_this();
		if (Url.rfind("http://", 0) != 0 && Url.rfind("https://", 0) != 0)
		{
			if (Engine::Refusal == Engine::ERefusal::AtOnce) Finish(nullptr, false);
			if (Engine::Refusal == Engine::ERefusal::Later) Engine::OnGameThread([Self] { Self->Finish(nullptr, false); });
			return false;
		}
		Engine::Sent.push_back(Verb + " " + Url);
		for (const std::string& Header : Headers) Engine::Sent.back() += "\n" + Header;
		Engine::Sent.back() += "\n\n" + Body;
		Engine::OnWorker([Self] { Self->Perform(); });
		return true;
	}

private:
	void Finish(FHttpResponsePtr Response, bool bSucceeded) { if (Complete.IsBound()) Complete.Execute(FHttpRequestPtr(shared_from_this()), Response, bSucceeded); }
	void Perform()
	{
		const std::shared_ptr<IHttpResponse> Response = std::make_shared<IHttpResponse>();
		CURL* Curl = curl_easy_init();
		curl_slist* List = nullptr;
		for (const std::string& Header : Headers) List = curl_slist_append(List, Header.c_str());
		curl_easy_setopt(Curl, CURLOPT_URL, Url.c_str());
		curl_easy_setopt(Curl, CURLOPT_HTTPHEADER, List);
		curl_easy_setopt(Curl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(Curl, CURLOPT_TIMEOUT_MS, static_cast<long>(Timeout * 1000.0f));
		if (Verb == "POST")
		{
			curl_easy_setopt(Curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(Body.size()));
			curl_easy_setopt(Curl, CURLOPT_POSTFIELDS, Body.data());
		}
		curl_easy_setopt(Curl, CURLOPT_WRITEDATA, &Response->Body);
		curl_easy_setopt(Curl, CURLOPT_WRITEFUNCTION, +[](char* Data, size_t Size, size_t Count, void* Out) { static_cast<std::string*>(Out)->append(Data, Size * Count); return Size * Count; });
		const bool bSucceeded = curl_easy_perform(Curl) == CURLE_OK;
		long Status = 0;
		curl_easy_getinfo(Curl, CURLINFO_RESPONSE_CODE, &Status);
		Response->Status = static_cast<int32>(Status);
		curl_slist_free_all(List);
		curl_easy_cleanup(Curl);
		Engine::OnGameThread([Self = shared_from_this(), Response, bSucceeded] { Self->Finish(FHttpResponsePtr(Response), bSucceeded); });
	}

	std::string Url, Verb, Body;
	std::vector<std::string> Headers;
	float Timeout = 0.0f;
	FHttpRequestCompleteDelegate Complete;
};

class FHttpModule
{
public:
	static FHttpModule& Get() { static FHttpModule Module; return Module; }
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> CreateRequest() { return MakeShared<IHttpRequest>(); }
};

struct FGenericPlatformHttp
{
	static FString UrlEncode(const FStringView In)
	{
		std::string Result;
		for (const char Character : std::string(Engine::Narrow(In)))
		{
			char Escaped[4];
			std::snprintf(Escaped, sizeof Escaped, "%%%02X", static_cast<uint8>(Character));
			Result += std::isalnum(static_cast<uint8>(Character)) || std::string("-_.~").find(Character) != std::string::npos ? std::string(1, Character) : Escaped;
		}
		return UTF8_TO_TCHAR(Result.c_str());
	}
};

// --- The screen ----------------------------------------------------------------

struct FColor { uint8 B, G, R, A; };

using FOnScreenshotCaptured = TMulticastDelegate<void(int32, int32, const TArray<FColor>&)>;
using FOnScreenshotRequestProcessed = TMulticastDelegate<void()>;

class FViewport
{
public:
	bool GetSceneHDREnabled() const { return bHDR; }

	bool bHDR = false;
};

class UGameViewportClient : public UObject
{
public:
	FViewport* Viewport = nullptr;
	static FOnScreenshotCaptured& OnScreenshotCaptured() { static FOnScreenshotCaptured Delegate; return Delegate; }
};

class UEngine
{
public:
	UGameViewportClient* GameViewport = nullptr;
};

inline UEngine* GEngine = nullptr;

struct FScreenshotRequest
{
	static void RequestScreenshot(bool bInShowUI) { bRequested = true; bShowUI = bInShowUI; }
	static bool IsScreenshotRequested() { return bRequested; }
	static bool ShouldShowUI() { return bShowUI; }
	static void Reset() { bRequested = bShowUI = false; }
	static FOnScreenshotRequestProcessed& OnScreenshotRequestProcessed() { static FOnScreenshotRequestProcessed Delegate; return Delegate; }

private:
	static inline bool bRequested = false, bShowUI = false;
};

namespace Engine
{
	inline FViewport Viewport;
	inline UGameViewportClient ViewportClient;
	inline UEngine Instance;
	/** Whether frames are drawn, and whether they can be read. */
	inline bool bDrawing = true, bReadable = true;
	/** The screenshots the engine wrote to disk itself, and the last one it handed over. */
	inline std::vector<std::string> Files;
	inline std::string LastFrame, LastImage;
	inline std::vector<std::string> Modules;

	inline void Draw()
	{
		if (!FScreenshotRequest::IsScreenshotRequested()) return;
		if (bReadable && Viewport.bHDR) Files.push_back("exr");
		else if (bReadable && UGameViewportClient::OnScreenshotCaptured().IsBound())
		{
			LastFrame = FScreenshotRequest::ShouldShowUI() ? "with the UI" : "without the UI";
			TArray<FColor> Bitmap;
			for (int32 At = 0; At < 64 * 36; ++At) Bitmap.Add({ 1, 2, 3, 255 });
			UGameViewportClient::OnScreenshotCaptured().Broadcast(64, 36, Bitmap);
		}
		else if (bReadable) Files.push_back("png");
		FScreenshotRequest::Reset();
		FScreenshotRequest::OnScreenshotRequestProcessed().Broadcast();
	}

	inline void Tick()
	{
		std::vector<std::function<void()>> Tasks;
		{
			std::lock_guard Guard(Lock);
			Tasks.swap(GameThread);
		}
		for (const auto& Task : Tasks) Task();
		if (bDrawing) Draw();
		FTSTicker::GetCoreTicker().Tick();
	}
}

enum class EGammaSpace { Linear, Pow22, sRGB };

struct FImageView
{
	FImageView(const FColor* InColors, int32 InSizeX, int32 InSizeY, EGammaSpace InGammaSpace) : Colors(InColors), SizeX(InSizeX), SizeY(InSizeY), GammaSpace(InGammaSpace) {}

	const FColor* Colors;
	int32 SizeX, SizeY;
	EGammaSpace GammaSpace;
};

struct FImageUtils
{
	static bool CompressImage(TArray64<uint8>& Out, const TCHAR* Extension, const FImageView& Image, int32 Quality = 0)
	{
		const bool bWorker = std::this_thread::get_id() != Engine::GameThreadId;
		const FColor& Last = Image.Colors[Image.SizeX * Image.SizeY - 1];
		Engine::LastImage = Engine::Narrow(Extension) + " " + std::to_string(Image.SizeX) + "x" + std::to_string(Image.SizeY) + " q" + std::to_string(Quality)
			+ " " + std::to_string(Last.R) + std::to_string(Last.G) + std::to_string(Last.B) + (Image.GammaSpace == EGammaSpace::sRGB ? " sRGB" : "") + (bWorker ? " worker" : " game");
		// A worker can't load the module that does it.
		if (std::find(Engine::Modules.begin(), Engine::Modules.end(), "ImageWrapper") == Engine::Modules.end()) return false;
		for (const uint8 Byte : { 0xFF, 0xD8, 0xFF, 0xE0, 0, 0, 0, 0, 0, 0, 0, 0 }) Out.Add(Byte);
		return true;
	}
};

struct FModuleManager
{
	static FModuleManager& Get() { static FModuleManager Manager; return Manager; }
	void LoadModule(const FName Name) { Engine::Modules.push_back(Engine::Narrow(Name.ToString())); }
};

// --- Objects -------------------------------------------------------------------

class FSubsystemCollectionBase {};

class UGameInstance;

class UGameInstanceSubsystem : public UObject
{
public:
	using Super = UGameInstanceSubsystem;
	virtual void Initialize(FSubsystemCollectionBase&) {}
	virtual void Deinitialize() {}
};

class UGameInstance : public UObject
{
public:
	template <typename T>
	T* GetSubsystem() const { return dynamic_cast<T*>(Subsystem); }

	UGameInstanceSubsystem* Subsystem = nullptr;
};

struct UGameplayStatics
{
	/** Here, the game instance is the only world context there is. */
	static UGameInstance* GetGameInstance(const UObject* WorldContextObject) { return const_cast<UGameInstance*>(dynamic_cast<const UGameInstance*>(WorldContextObject)); }
};

class UBlueprintAsyncActionBase : public UObject
{
public:
	virtual void Activate() {}
	virtual void RegisterWithGameInstance(const UObject* WorldContextObject) { bRegistered = WorldContextObject != nullptr; }
	virtual void SetReadyToDestroy() { bReadyToDestroy = true; }

	bool bRegistered = false, bReadyToDestroy = false;
};

namespace Engine
{
	inline std::vector<std::unique_ptr<UObject>> Objects;
}

template <typename T>
T* NewObject()
{
	T* Object = new T();
	Engine::Objects.emplace_back(Object);
	return Object;
}
