#include "heap.hpp"
#include "script/runtime.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
using script::Fault;
using script::Handle;
using script::HostCall;
using script::TypeId;
using script::Value;

// Engine objects for the tests: slots that are reused, with a generation bumped on each removal.
struct World {
    struct Slot {
        TypeId type = 0;
        std::uint32_t generation = 1;
        bool live = false;
        std::string name;
    };
    std::vector<Slot> slots;

    Handle make(TypeId type, std::string name) {
        std::size_t index = 0;
        while (index < slots.size() && slots[index].live) ++index;
        if (index == slots.size()) slots.emplace_back();
        Slot& slot = slots[index];
        slot.type = type;
        slot.live = true;
        slot.name = std::move(name);
        return {type, static_cast<std::uint32_t>(index), slot.generation};
    }
    void remove(Handle handle) {
        slots[handle.index].live = false;
        ++slots[handle.index].generation;
    }
    bool alive(const Handle& handle) const {
        return handle.index < slots.size() && slots[handle.index].live && slots[handle.index].generation == handle.generation && slots[handle.index].type == handle.type;
    }
};

Handle self_handle(const HostCall& call) { return std::get<script::Object>(call.self).handle; }

// The host the tests register: a few classes, a struct, constants and functions in the shapes of
// the inventory's host API, written for these tests.
struct TestHost {
    script::Host host;
    World world;
    std::vector<std::string> log;
    script::Runtime* runtime = nullptr;
    script::Module* module = nullptr;
    std::uintptr_t deepest = std::numeric_limits<std::uintptr_t>::max();  // The lowest stack address Game::Probe saw.
    TypeId actor, game_object, person, vehicle, command, vector, parameter, callback, scoring;

    TestHost() {
        actor = host.add_class("Actor");
        game_object = host.add_class("GameObject", "Actor");
        person = host.add_class("Person", "GameObject");
        vehicle = host.add_class("Vehicle", "GameObject");
        command = host.add_class("CommandScript");
        vector = host.add_struct("struct Vector { float x; float y; float z; };");
        // The fields missions read of the structs their callbacks receive (inventory section 3).
        // In C++ terms the four values are a union; here the host fills the one it means.
        parameter = host.add_struct("struct ActionParameter { int iValue; float fValue; bool bValue; void* pValue; };");
        callback = host.add_struct("struct ActionCallback { GameObject* Owner; ActionParameter Parameters[8]; };");
        scoring = host.add_struct("struct Mission::MissionScoring { float Efficiency; float ThingsResult; float PersonResult; };");
        host.add_enum("ActionCallbackResult");
        host.add_constant("NULL", 0);
        host.add_constant("ACTION_NEWLIST", 0);
        host.add_constant("ACTION_CONTINUE", 1);
        host.add_constant("Math::RANDMAX", 32767);
        host.alive = [this](const Handle& handle) { return world.alive(handle); };

        host.add("CommandScript(const char*, const char*)", [this](HostCall& call) -> Value {
            log.push_back("base " + std::string(call.text(0)) + " " + std::string(call.text(1)));
            return script::Object{command, world.make(command, std::string(call.text(1)))};
        });
        host.add("~CommandScript()", [this](HostCall& call) -> Value {
            log.push_back("release " + world.slots[self_handle(call).index].name);
            world.remove(self_handle(call));
            return {};
        });
        host.add("void CommandScript::SetIcon(const char*)", [this](HostCall& call) -> Value {
            log.push_back(world.slots[self_handle(call).index].name + " icon " + std::string(call.text(0)));
            return {};
        });
        host.add("bool Actor::IsValid()", [this](HostCall& call) -> Value { return self_handle(call).type != 0 && world.alive(self_handle(call)); });
        host.add("int GameObject::GetID()", [](HostCall& call) -> Value { return static_cast<std::int32_t>(self_handle(call).index); });
        host.add("const char* GameObject::GetName()", [this](HostCall& call) -> Value { return script::text(world.slots[self_handle(call).index].name); });
        host.add("void GameObject::SetName(const char*)", [this](HostCall& call) -> Value {
            world.slots[self_handle(call).index].name = call.text(0);
            return {};
        });
        // A wrapper built from a pointer of another class refers to the same object if it is one.
        for (const auto& [name, type] : {std::pair{"Vehicle", vehicle}, std::pair{"Person", person}}) {
            host.add(std::string(name) + "(GameObject*)", [this, type](HostCall& call) -> Value {
                const Handle handle = call.handle(0);
                return script::Object{type, handle.type == type ? handle : Handle{}};
            });
        }
        host.add("Vector(float, float, float)", [this](HostCall& call) -> Value {
            Value made = call.record(vector);
            auto& fields = std::get<script::Record>(made).store->slots;
            for (std::size_t i = 0; i < 3; ++i) fields[i] = static_cast<float>(call.real(i));
            return made;
        });
        // Component by component, as the inventory's scripts use Vector's operators.
        const auto components = [](const Value& v) {
            const auto& fields = std::get<script::Record>(v).store->slots;
            return std::array<float, 3>{std::get<float>(fields[0]), std::get<float>(fields[1]), std::get<float>(fields[2])};
        };
        const auto made = [this](HostCall& call, std::array<float, 3> xyz) {
            Value result = call.record(vector);
            auto& fields = std::get<script::Record>(result).store->slots;
            for (std::size_t i = 0; i < 3; ++i) fields[i] = xyz[i];
            return result;
        };
        host.add("Vector operator+(Vector, Vector)", [=](HostCall& call) -> Value {
            const auto a = components(call.arguments[0]), b = components(call.arguments[1]);
            return made(call, {a[0] + b[0], a[1] + b[1], a[2] + b[2]});
        });
        host.add("Vector operator-(Vector, Vector)", [=](HostCall& call) -> Value {
            const auto a = components(call.arguments[0]), b = components(call.arguments[1]);
            return made(call, {a[0] - b[0], a[1] - b[1], a[2] - b[2]});
        });
        host.add("Vector operator-(Vector)", [=](HostCall& call) -> Value {
            const auto a = components(call.arguments[0]);
            return made(call, {-a[0], -a[1], -a[2]});
        });
        host.add("Vector operator*(Vector, float)", [=](HostCall& call) -> Value {
            const auto a = components(call.arguments[0]);
            const auto k = static_cast<float>(call.real(1));
            return made(call, {a[0] * k, a[1] * k, a[2] * k});
        });
        host.add("bool operator==(Vector, Vector)", [=](HostCall& call) -> Value { return components(call.arguments[0]) == components(call.arguments[1]); });
        host.add("void operator+=(Vector&, Vector)", [=](HostCall& call) -> Value {
            const auto b = components(call.arguments[1]);
            const auto* target = std::get_if<script::Pointer>(&call.arguments[0]);
            const Value current = target->store.lock()->slots[target->index];
            const auto a = components(current);
            call.store(0, made(call, {a[0] + b[0], a[1] + b[1], a[2] + b[2]}));
            return {};
        });
        host.add("float Vector::Length()", [](HostCall& call) -> Value {
            const auto& fields = std::get<script::Record>(call.self).store->slots;
            const float x = std::get<float>(fields[0]), y = std::get<float>(fields[1]), z = std::get<float>(fields[2]);
            return std::sqrt(x * x + y * y + z * z);
        });
        host.add("GameObject* Game::Find(const char*)", [this](HostCall& call) -> Value {
            for (std::size_t i = 0; i < world.slots.size(); ++i) {
                const World::Slot& slot = world.slots[i];
                if (slot.live && slot.name == call.text(0)) return script::Object{game_object, {slot.type, static_cast<std::uint32_t>(i), slot.generation}};
            }
            return script::Object{game_object, {}};
        });
        host.add("void Game::Remove(GameObject*)", [this](HostCall& call) -> Value {
            world.remove(call.handle(0));
            return {};
        });
        host.add("void Game::GetTime(int&, int&, int&)", [](HostCall& call) -> Value {
            call.store(0, 12);
            call.store(1, 34);
            call.store(2, 56);
            return {};
        });
        host.add("void Math::Fill(float*, int)", [](HostCall& call) -> Value {
            for (std::int32_t i = 0; i < call.integer(1); ++i) call.store(0, static_cast<float>(i) * 0.5f, static_cast<std::size_t>(i));
            return {};
        });
        host.add("const char* Game::Text(int)", [](HostCall& call) -> Value { return script::text(std::string(static_cast<std::size_t>(call.integer(0)), 'x')); });
        host.add("int Game::Refuse()", [](HostCall&) -> Value { throw script::HostError("refused"); });
        host.add("void Game::Probe()", [this](HostCall&) -> Value {
            const char marker = 0;
            deepest = std::min(deepest, reinterpret_cast<std::uintptr_t>(&marker));
            return {};
        });
        host.add("int Game::Run(const char*)", [this](HostCall& call) -> Value {
            const Value result = runtime->call(*module, call.text(0), {});
            return result;
        });
        host.add("void System::Log(const char*, ...)", [this](HostCall& call) -> Value {
            log.push_back(call.format(0));
            return {};
        });
        host.add("int snprintf(char*, int, const char*, ...)", [](HostCall& call) -> Value {
            const std::string text = call.format(2);
            call.write(0, std::string_view(text).substr(0, static_cast<std::size_t>(std::max(0, call.integer(1) - 1))));
            return static_cast<std::int32_t>(text.size());
        });
    }
};

// Scripts are loaded through the content resolver, so the tests write them under a root.
struct Scripts {
    std::filesystem::path root;
    explicit Scripts(std::string_view name = "openem4-runtime-test") : root(std::filesystem::temp_directory_path() / name) { std::filesystem::remove_all(root); }
    ~Scripts() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    std::string write(std::string_view name, std::string_view text) const {
        const std::filesystem::path file = root / "Scripts" / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
        return "mod:Scripts/" + std::string(name);
    }
};

struct Fixture {
    TestHost test;
    Scripts scripts;
    script::Runtime runtime;
    std::vector<std::unique_ptr<script::Module>> modules;

    explicit Fixture(script::Limits limits = {}) : runtime(test.host, limits) { test.runtime = &runtime; }

    script::Module& load(std::string_view text, std::string_view name = "test.script") {
        const std::filesystem::path root = scripts.root;
        modules.push_back(runtime.load(std::span(&root, 1), scripts.write(name, text), 7));
        test.module = modules.back().get();
        return *modules.back();
    }
    Value call(std::string_view function, std::vector<Value> arguments = {}) { return runtime.call(*modules.back(), function, arguments); }
    Value call(std::string_view object, std::string_view method, std::vector<Value> arguments = {}) {
        return runtime.call(*modules.back(), object, method, arguments);
    }
    std::int32_t integer(std::string_view function, std::vector<Value> arguments = {}) { return std::get<std::int32_t>(call(function, std::move(arguments))); }
};

template <typename Run>
script::RuntimeError failure(Run&& run) {
    try {
        run();
    } catch (const script::RuntimeError& error) {
        return error;
    }
    FAIL("the script did not fail");
    return script::RuntimeError(Fault::script, "", {}, "", {});
}

std::string text_of(const Value& value) { return std::get<script::String>(value).chars->text; }
}

TEST_CASE("Host declarations are checked when they are registered") {
    script::Host host;
    host.add_class("GameObject");
    const auto refused = [&](auto&& add) -> std::string {
        try {
            add();
        } catch (const content::Error& error) {
            return error.what();
        }
        return "registered";
    };
    CHECK(refused([&] { host.add_class("Person", "Actor"); }) == "base class 'Actor' of 'Person' is not registered");
    CHECK(refused([&] { host.add_class("GameObject"); }) == "type 'GameObject' is already registered");
    CHECK(refused([&] { host.add("bool Missing::IsValid()", {}); }) == "registered");  // A function of the scope Missing.
    CHECK(refused([&] { host.add("void GameObject::Move(Vector)", {}); }) == "host signature 'void GameObject::Move(Vector)':1:23: type 'Vector' is not registered");
    CHECK(refused([&] { host.add("void GameObject::Move(int", {}); }) == "host signature 'void GameObject::Move(int':1:26: expected ')'");
    CHECK(refused([&] { host.add("Vector(float)", {}); }) == "host signature 'Vector(float)': 'Vector' is not a registered class or struct");
    CHECK(refused([&] { host.add_struct("struct Box { float size[n]; };"); }) == "field 'size' in 'Box' needs a positive number as its size");
    CHECK(refused([&] { host.add_struct("struct Mission::Score { float Value; };"); }) == "registered");
    CHECK(refused([&] { host.add_struct("struct Mission::Score { float Value; };"); }) == "type 'Mission::Score' is already registered");
    CHECK(refused([&] { host.add_struct("struct A::B::C { float Value; };"); }) == "a host struct's name has one scope at most, not 'struct A::B::C { float Value; };'");
    CHECK(refused([&] { host.add_constant("NULL", 0); host.add_constant("NULL", 0); }) == "constant 'NULL' is already registered");
    host.add_struct("struct Vector { float x; float y; float z; };");
    CHECK(refused([&] { host.add("Vector operator-(Vector, Vector)", {}); }) == "registered");
    CHECK(refused([&] { host.add("int operator+(int, int)", {}); }) == "host signature 'int operator+(int, int)':1:13: 'operator+' needs a registered struct as a parameter");
    CHECK(refused([&] { host.add("bool operator!(Vector)", {}); }) == "host signature 'bool operator!(Vector)':1:14: expected an operator the dialect has after 'operator'");
    CHECK(refused([&] { host.add("Vector operator*(Vector)", {}); }) == "host signature 'Vector operator*(Vector)':1:16: 'operator*' takes two parameters");
    CHECK(refused([&] { host.add("void operator+=(Vector, Vector)", {}); }) == "host signature 'void operator+=(Vector, Vector)':1:14: 'operator+=' takes the struct it changes first, by reference");
    CHECK(refused([&] { host.add("void f(char c = 'x')", {}); }) == "host signature 'void f(char c = 'x')':1:17: character literals are not supported");
}

TEST_CASE("Arithmetic and conversions follow C++, with overflow and float-to-int results defined") {
    Fixture fixture;
    fixture.load(R"(
int Divide() { return 7 / -2; }
int Remainder() { return -7 % 3; }
int Overflow() { int x = 2147483647; x++; return x; }
float Mixed() { return 1 / 2 + 1.5f; }
double Third() { return 1.0 / 3; }
int Truncate() { return (int)-2.9f; }
int OutOfRange() { return (int)1e30f; }
int Narrow() { char c = 300; return c; }
int Unsigned() { unsigned short u = -1; return u; }
bool Logic() { return 3 && 0.0f == 0 && !(2 < 1); }
int Bits() { return 6 & 3 | 8; }
int Compound() { int a = 10; a += 5; a -= 3; a *= 2; a /= 4; a %= 4; a |= 8; a &= 12; return a; }
int Steps() { int i = 5; int a = i++; int b = ++i; int c = i--; int d = --i; return a * 1000 + b * 100 + c * 10 + d; }
int Choice(int a) { return a > 0 ? 1 : -1; }
enum { FIRST, SECOND = 5, THIRD, MASK = SECOND | 2 };
int Enumerators() { return THIRD * 10 + MASK; }
int Process() { return PROCESS_ID; }
int Scoped() { return Math::RANDMAX; }
float Assigned() { int i = 0; float f = 2; i = 2.75f; f = i / 4; return f + i; }
int ByZero() { int zero = 0; return 1 / zero; }
int Overflowing() { int lowest = -2147483647 - 1; return lowest / -1; }
float FloatByZero() { float zero = 0; return 1 / zero; }
)");
    REQUIRE(fixture.integer("Divide") == -3);
    REQUIRE(fixture.integer("Remainder") == -1);
    REQUIRE(fixture.integer("Overflow") == std::numeric_limits<std::int32_t>::min());
    REQUIRE(std::get<float>(fixture.call("Mixed")) == 1.5f);
    REQUIRE(std::get<double>(fixture.call("Third")) == 1.0 / 3);
    REQUIRE(fixture.integer("Truncate") == -2);
    REQUIRE(fixture.integer("OutOfRange") == std::numeric_limits<std::int32_t>::min());
    REQUIRE(fixture.integer("Narrow") == 44);
    REQUIRE(fixture.integer("Unsigned") == 65535);
    REQUIRE(std::get<bool>(fixture.call("Logic")));
    REQUIRE(fixture.integer("Bits") == 10);
    REQUIRE(fixture.integer("Compound") == 8);
    REQUIRE(fixture.integer("Steps") == 5775);
    REQUIRE(fixture.integer("Choice", {std::int32_t{3}}) == 1);
    REQUIRE(fixture.integer("Choice", {-2.5f}) == -1);
    REQUIRE(fixture.integer("Enumerators") == 67);
    REQUIRE(fixture.integer("Process") == 7);
    REQUIRE(fixture.integer("Scoped") == 32767);
    REQUIRE(std::get<float>(fixture.call("Assigned")) == 2.0f);
    REQUIRE(std::isinf(std::get<float>(fixture.call("FloatByZero"))));

    const script::RuntimeError zero = failure([&] { fixture.call("ByZero"); });
    REQUIRE(zero.fault == Fault::script);
    REQUIRE(zero.message == "integer division by zero");
    REQUIRE(zero.where == script::Location{21, 39});
    REQUIRE(failure([&] { fixture.call("Overflowing"); }).message == "integer division overflows");
}

TEST_CASE("A function that ends without return gives the zero of its return type and no error") {
    Fixture fixture;
    fixture.load(R"(
int gRan = 0;
int Count() { gRan++; }
bool Flag() { gRan++; }
int Sometimes(int a) { if (a > 0) return 5; }
int Ran() { return gRan; }
float Real() { }
const char* Text() { }
GameObject* Thing() { }
)");
    REQUIRE(fixture.integer("Count") == 0);
    REQUIRE_FALSE(std::get<bool>(fixture.call("Flag")));
    REQUIRE(fixture.integer("Ran") == 2);
    REQUIRE(fixture.integer("Sometimes", {std::int32_t{1}}) == 5);
    REQUIRE(fixture.integer("Sometimes", {std::int32_t{0}}) == 0);
    // Not observed on the original: the other types give their zero, null or empty value.
    REQUIRE(std::get<float>(fixture.call("Real")) == 0.0f);
    REQUIRE(std::get<script::String>(fixture.call("Text")).chars == nullptr);
    REQUIRE(std::get<script::Object>(fixture.call("Thing")).handle == Handle{});
}

TEST_CASE("Every control-flow form runs as in C++") {
    Fixture fixture;
    fixture.load(R"(
int Loops()
{
	int total = 0;
	for (int i = 0; i < 10; i++) { if (i == 2) continue; if (i == 7) break; total += i; }
	int j = 0;
	while (j < 5) j++;
	for (;;) { j += 10; if (j > 30) break; }
	while (true) { if (j > 0) break; }
	for (int k = 0; k < 3; k++) for (int m = 0; m < 3; m++) { if (m == 1) break; total++; }
	return total * 100 + j;
}
int Chain(int x) { if (x < 0) return -1; else if (x == 0) return 0; else if (x < 10) return 1; else return 2; }
int Choose(int x)
{
	int r = 0;
	switch (x)
	{
		case 1: r = 10;
		case 2: r += 20; break;
		case 3: { r = 30; break; }
		default: r = -1;
	}
	return r;
}
int Find() { for (int i = 0; i < 100; i++) { if (i * i > 50) return i; } return -1; }
int Nested() { int n = 0; for (int i = 0; i < 4; i++) { switch (i) { case 1: continue; case 2: n += 100; break; } n++; } return n; }
)");
    REQUIRE(fixture.integer("Loops") == 2235);
    REQUIRE(fixture.integer("Chain", {std::int32_t{-5}}) == -1);
    REQUIRE(fixture.integer("Chain", {std::int32_t{0}}) == 0);
    REQUIRE(fixture.integer("Chain", {std::int32_t{5}}) == 1);
    REQUIRE(fixture.integer("Chain", {std::int32_t{50}}) == 2);
    REQUIRE(fixture.integer("Choose", {std::int32_t{1}}) == 30);
    REQUIRE(fixture.integer("Choose", {std::int32_t{2}}) == 20);
    REQUIRE(fixture.integer("Choose", {std::int32_t{3}}) == 30);
    REQUIRE(fixture.integer("Choose", {std::int32_t{9}}) == -1);
    REQUIRE(fixture.integer("Find") == 8);
    REQUIRE(fixture.integer("Nested") == 103);
}

TEST_CASE("Locals have function scope, are zero when not initialized and may be declared again") {
    Fixture fixture;
    fixture.load(R"(
int AfterBlock() { if (true) { int late = 4; } return late; }
int Twice() { int n = 1; int n = 7; return n; }
int Shadow() { int x = 1; { int x = 2; } return x; }
int Zero() { int count; count++; return count; }
int EachTime() { int s = 0; for (int i = 0; i < 3; i++) { int k; k += i; s += k; } return s; }
int LoopVariable() { for (int i = 0; i < 4; i++) {} return i; }
int Counter() { static int calls = 0; calls++; return calls; }
)");
    // Inventory section 2: 1,655 uses after the block in 48 files, 211 redeclarations in 81.
    REQUIRE(fixture.integer("AfterBlock") == 4);
    REQUIRE(fixture.integer("Twice") == 7);
    REQUIRE(fixture.integer("Shadow") == 2);
    REQUIRE(fixture.integer("Zero") == 1);
    REQUIRE(fixture.integer("EachTime") == 3);
    REQUIRE(fixture.integer("LoopVariable") == 4);
    REQUIRE(fixture.integer("Counter") == 1);
    REQUIRE(fixture.integer("Counter") == 2);
}

TEST_CASE("Strings compare by their text in switch and ==, and printf formats them") {
    Fixture fixture;
    fixture.load(R"(
const char NAME_A[] = "alpha";
const char NAME_B[] = "beta";
const char* gNames[] = { "one", NAME_B, "three" };
int Which(const char* name)
{
	switch (name) { case NAME_A: return 1; case NAME_B: case "gamma": return 2; default: return 0; }
}
bool IsAlpha(const char* name) { return name == "alpha" && "alpha" == name && name != NAME_B; }
bool IsNull(const char* name) { return name == NULL; }
int Formatted()
{
	char buf[16];
	int written = snprintf(buf, 16, "%s-%d", NAME_B, 42);
	switch (buf) { case "beta-42": return written; }
	return -1;
}
int Truncated() { char buf[4]; snprintf(buf, 4, "%d", 123456); if (buf == "123") return 1; return 0; }
int Listed() { if (gNames[1] == "beta") return 3; return 0; }
void Log() { System::Log("%d|%5.2f|%s|%x|%c|%%|%-4d|%03d", 42, 3.14159f, NAME_A, 255, 65, 7, 5); }
int Character() { return NAME_A[2]; }
void Constant() { snprintf(NAME_A, 6, "x"); }
void Mismatch() { System::Log("%d", 1.5f); }
void Missing() { System::Log("%s %s", "one"); }
)");
    REQUIRE(fixture.integer("Which", {script::text("alpha")}) == 1);
    REQUIRE(fixture.integer("Which", {script::text("gamma")}) == 2);
    REQUIRE(fixture.integer("Which", {script::text("beta")}) == 2);
    REQUIRE(fixture.integer("Which", {script::text("delta")}) == 0);
    REQUIRE(std::get<bool>(fixture.call("IsAlpha", {script::text("alpha")})));
    REQUIRE_FALSE(std::get<bool>(fixture.call("IsAlpha", {script::text("beta")})));
    REQUIRE(std::get<bool>(fixture.call("IsNull", {script::String{}})));
    REQUIRE(fixture.integer("Formatted") == 7);
    REQUIRE(fixture.integer("Truncated") == 1);
    REQUIRE(fixture.integer("Listed") == 3);
    fixture.call("Log");
    REQUIRE(fixture.test.log.back() == "42| 3.14|alpha|ff|A|%|7   |005");
    REQUIRE(fixture.integer("Character") == 'p');

    const script::RuntimeError constant = failure([&] { fixture.call("Constant"); });
    REQUIRE(constant.fault == Fault::host);
    REQUIRE(constant.message == "argument 0 is a constant string in 'snprintf'");
    REQUIRE(failure([&] { fixture.call("Mismatch"); }).message == "format %d needs an integer argument in 'System::Log'");
    REQUIRE(failure([&] { fixture.call("Missing"); }).message == "format '%s %s' has more conversions than arguments in 'System::Log'");
}

TEST_CASE("Objects get one instance each, with fields, methods, enums and a host part") {
    Fixture fixture;
    script::Module& module = fixture.load(R"(
struct Entry { int id; float weight; };
object Patrol : CommandScript
{
	int mCount = 3;
	Entry mEntries[2];
	enum Mode { MODE_IDLE, MODE_BUSY = 4 };
	Patrol() { SetIcon("patrol"); mEntries[1].id = 7; }
	~Patrol() { System::Log("bye %d", mCount); }
	int Bump(int by) { mCount += by; return Helper(); }
	int Helper() { return mCount * 10 + mEntries[1].id + MODE_BUSY; }
	Entry Copy() { Entry e = mEntries[1]; e.id = 99; return e; }
	int CopyCheck() { Entry e = Copy(); return e.id * 100 + mEntries[1].id; }
	int Fib(int n) { if (n < 2) return n; return Fib(n - 1) + Fib(n - 2); }
	float Measure() { Vector v(3, 4, 0); Vector w = v; w.x = 0; return v.Length() + w.Length(); }
	int Pointer() { Entry e; Entry* p = &e; p->id = 5; e.id += 1; return p->id; }
};
object Idle : CommandScript { };
)");
    REQUIRE(module.errors().empty());
    REQUIRE(module.instances().size() == 2);
    REQUIRE(module.instances()[0].name == "Patrol");
    REQUIRE(module.instances()[0].base == "CommandScript");
    // The rewrite passes the class's and the object's names to the base constructor (inventory section 3).
    REQUIRE(fixture.test.log == std::vector<std::string>{"base CLASS_Patrol Patrol", "Patrol icon patrol", "base CLASS_Idle Idle"});
    REQUIRE(module.defines("Patrol", "Bump"));
    REQUIRE_FALSE(module.defines("Patrol", "Missing"));

    REQUIRE(std::get<std::int32_t>(fixture.call("Patrol", "Bump", {std::int32_t{2}})) == 61);
    REQUIRE(std::get<std::int32_t>(fixture.call("Patrol", "Bump", {std::int32_t{1}})) == 71);
    REQUIRE(std::get<std::int32_t>(fixture.call("Patrol", "CopyCheck")) == 9907);
    REQUIRE(std::get<std::int32_t>(fixture.call("Patrol", "Fib", {std::int32_t{20}})) == 6765);
    REQUIRE(std::get<float>(fixture.call("Patrol", "Measure")) == 9.0f);
    REQUIRE(std::get<std::int32_t>(fixture.call("Patrol", "Pointer")) == 6);

    // Unloading runs destructors, newest first, then releases each host part.
    fixture.test.log.clear();
    REQUIRE(fixture.runtime.unload(module).empty());
    REQUIRE(fixture.test.log == std::vector<std::string>{"release Idle", "bye 6", "release Patrol"});
}

TEST_CASE("References, arrays and wrappers pass to script and host functions") {
    Fixture fixture;
    fixture.load(R"(
void Twice(int& x) { x = x * 2; }
int UseReference() { int a = 21; Twice(a); return a; }
int Time() { int h; int m; int s; Game::GetTime(h, m, s); return h * 10000 + m * 100 + s; }
float Fill() { float m[3]; Math::Fill(m, 3); return m[0] + m[1] + m[2]; }
void Squares(int list[], int n) { for (int i = 0; i < n; i++) list[i] = i * i; }
int UseArray() { int v[4]; Squares(v, 4); return v[3]; }
int Wrap(GameObject* obj)
{
	Vehicle v(obj);
	if (!v.IsValid()) return -1;
	GameObject* back = &v;
	Actor* actor = back;
	return back->GetID();
}
int Assign(GameObject* obj) { Person p = obj; if (p.IsValid()) return 1; return 0; }
int Downcast(GameObject* obj) { Person* p = (Person*)obj; return p->GetID(); }
const char* Rename(GameObject* obj) { obj->SetName("renamed"); return obj->GetName(); }
int Literal() { int h; Game::GetTime(1, h, h); return 0; }
)");
    TestHost& test = fixture.test;
    const Handle car = test.world.make(test.vehicle, "car");
    const Handle walker = test.world.make(test.person, "walker");
    REQUIRE(fixture.integer("UseReference") == 42);
    REQUIRE(fixture.integer("Time") == 123456);
    REQUIRE(std::get<float>(fixture.call("Fill")) == 1.5f);
    REQUIRE(fixture.integer("UseArray") == 9);
    // Vehicle v(Caller) refers to the same object (inventory section 2).
    REQUIRE(fixture.integer("Wrap", {script::Object{test.game_object, car}}) == static_cast<std::int32_t>(car.index));
    REQUIRE(fixture.integer("Wrap", {script::Object{test.game_object, walker}}) == -1);
    REQUIRE(fixture.integer("Assign", {script::Object{test.game_object, walker}}) == 1);
    REQUIRE(fixture.integer("Downcast", {script::Object{test.game_object, walker}}) == static_cast<std::int32_t>(walker.index));
    REQUIRE(text_of(fixture.call("Rename", {script::Object{test.vehicle, car}})) == "renamed");

    // A C-style downcast is checked: an unchecked one is a risk the inventory lists (section 7).
    const script::RuntimeError downcast = failure([&] { fixture.call("Downcast", {script::Object{test.game_object, car}}); });
    REQUIRE(downcast.fault == Fault::script);
    REQUIRE(downcast.message == "a Vehicle is not a Person");
    const script::RuntimeError literal = failure([&] { fixture.call("Literal"); });
    REQUIRE(literal.fault == Fault::arguments);
    REQUIRE(literal.message == "'Game::GetTime' takes (int&, int&, int&), not (int, int, int)");
}

TEST_CASE("Globals keep their values across callbacks, and each load of a file has its own") {
    Fixture fixture;
    const char* source = R"(
int gCalls = 0;
const int LIMIT = 2;
int Count() { gCalls++; return gCalls; }
void Write() { LIMIT = 3; }
)";
    script::Module& first = fixture.load(source);
    REQUIRE(fixture.integer("Count") == 1);
    REQUIRE(fixture.integer("Count") == 2);
    script::Module& second = fixture.load(source);
    REQUIRE(std::get<std::int32_t>(fixture.runtime.call(second, "Count", {})) == 1);
    REQUIRE(std::get<std::int32_t>(fixture.runtime.call(first, "Count", {})) == 3);
    REQUIRE(failure([&] { fixture.call("Write"); }).message == "cannot assign to a constant");
}

TEST_CASE("A handle to a deleted object, or to its reused slot, fails before the host sees it, and its IsValid is false") {
    Fixture fixture;
    fixture.load(R"(
GameObject* gKept;
void Keep(GameObject* obj) { gKept = obj; }
int Use() { return gKept->GetID(); }
bool Valid() { return gKept->IsValid(); }
bool Same(GameObject* obj) { return obj == gKept; }
void Pass() { Game::Remove(gKept); }
int Fresh() { GameObject* obj = Game::Find("new"); return obj->GetID(); }
)");
    TestHost& test = fixture.test;
    const Handle old = test.world.make(test.vehicle, "old");
    fixture.call("Keep", {script::Object{test.game_object, old}});
    REQUIRE(fixture.integer("Use") == static_cast<std::int32_t>(old.index));
    REQUIRE(std::get<bool>(fixture.call("Valid")));

    test.world.remove(old);
    const script::RuntimeError deleted = failure([&] { fixture.call("Use"); });
    REQUIRE(deleted.fault == Fault::stale_handle);
    REQUIRE(deleted.message == "a Vehicle handle (slot 0, generation 1) no longer names an object");
    REQUIRE_FALSE(std::get<bool>(fixture.call("Valid")));
    // The slot is reused by a new object: the kept handle is still stale, the new one works.
    const Handle reused = test.world.make(test.person, "new");
    REQUIRE(reused.index == old.index);
    REQUIRE(failure([&] { fixture.call("Use"); }).fault == Fault::stale_handle);
    REQUIRE_FALSE(std::get<bool>(fixture.call("Valid")));
    REQUIRE(failure([&] { fixture.call("Pass"); }).fault == Fault::stale_handle);
    REQUIRE_FALSE(std::get<bool>(fixture.call("Same", {script::Object{test.game_object, reused}})));
    REQUIRE(fixture.integer("Fresh") == static_cast<std::int32_t>(reused.index));
}

TEST_CASE("An order to an object held by value that names nothing does nothing, and any other call on it reaches the host") {
    Fixture fixture;
    fixture.load(R"(
Vehicle gNone;
void Order() { gNone.SetName("renamed"); }
int Ask() { return gNone.GetID(); }
void Through(GameObject* obj) { obj->SetName("renamed"); }
)");
    TestHost& test = fixture.test;
    const Handle first = test.world.make(test.vehicle, "first");
    fixture.call("Order");
    CHECK(test.world.slots[first.index].name == "first");
    CHECK(fixture.integer("Ask") == 0);
    // This host does not look at the handle, so a null one renames the object of slot 0.
    fixture.call("Through", {script::Object{test.game_object, {}}});
    CHECK(test.world.slots[first.index].name == "renamed");
}

TEST_CASE("Calls the host has not registered fail with their name, location and argument shapes") {
    Fixture fixture;
    fixture.load(R"(
void Undefined() { Missing(1, "x", 2.5f); }
void Method(GameObject* obj) { obj->Fly(3, obj); }
int Constant() { return MISSING_CONSTANT; }
int Scoped() { return Game::MISSING; }
void WrongCount(GameObject* obj) { obj->GetID(5); }
void WrongKind(GameObject* obj) { obj->SetName(5); }
void NotFunction() { ACTION_NEWLIST(); }
void Construct() { Person p(1, 2); }
void Files() { fopen("save.txt", "w"); }
void Processes() { system("calc.exe"); }
void Libraries() { LoadLibrary("x.dll"); }
void Spawn() { CreateProcess("x.exe"); }
void Erase() { remove("Data/Scripts/startup.script"); }
void Environment() { System::SetEnv("e4_doocclusion", 0); }
void Boost() { Process::Boost(PROCESS_ID, 1); }
void Kill() { Process::Kill(); }
)");
    const Value object = script::Object{fixture.test.game_object, fixture.test.world.make(fixture.test.vehicle, "car")};
    const script::RuntimeError missing = failure([&] { fixture.call("Undefined"); });
    REQUIRE(missing.fault == Fault::unregistered);
    REQUIRE(missing.message == "function 'Missing(int, const char*, float)' is not declared or registered");
    REQUIRE(missing.file == "mod:Scripts/test.script");
    REQUIRE(missing.where == script::Location{2, 27});
    REQUIRE(std::string(missing.what()).starts_with("mod:Scripts/test.script:2:27: function 'Missing(int, const char*, float)'"));
    REQUIRE(failure([&] { fixture.call("Method", {object}); }).message == "method 'GameObject::Fly(int, GameObject*)' is not registered");
    REQUIRE(failure([&] { fixture.call("Constant"); }).message == "'MISSING_CONSTANT' is not declared or registered");
    REQUIRE(failure([&] { fixture.call("Scoped"); }).message == "'Game::MISSING' is not declared or registered");
    const script::RuntimeError count = failure([&] { fixture.call("WrongCount", {object}); });
    REQUIRE(count.fault == Fault::arguments);
    REQUIRE(count.message == "'GameObject::GetID' takes (), not (int)");
    REQUIRE(failure([&] { fixture.call("WrongKind", {object}); }).message == "'GameObject::SetName' takes (const char*), not (int)");
    REQUIRE(failure([&] { fixture.call("NotFunction"); }).message == "'ACTION_NEWLIST' is not a function");
    REQUIRE(failure([&] { fixture.call("Construct"); }).message == "'Person' takes (GameObject*), not (int, int)");

    // The interpreter offers no file, process or environment access of its own (inventory section 7).
    for (const char* call : {"Files", "Processes", "Libraries", "Spawn", "Erase", "Environment", "Boost", "Kill"}) {
        INFO(call);
        REQUIRE(failure([&] { fixture.call(call); }).fault == Fault::unregistered);
    }
}

TEST_CASE("Constructs the runtime does not implement fail as unsupported") {
    Fixture fixture;
    fixture.load(R"(
object Helper : CommandScript { };
void Delete(GameObject* obj) { delete obj; }
void Poke() { char name[4]; name[0] = 0; }
struct Entry { int id; };
int Add() { Entry a; Entry b = a + a; return b.id; }
void Reinterpret(GameObject* obj) { int* p = reinterpret_cast<int*>(obj); }
void Local() { Helper copy; }
)");
    const Value object = script::Object{fixture.test.game_object, fixture.test.world.make(fixture.test.vehicle, "car")};
    struct Case {
        const char* function;
        std::string message;
    };
    const std::vector<Case> cases{
        {"Delete", "delete is not supported"},
        {"Poke", "writing one character of a string is not supported"},
        {"Add", "operators on 'Entry' are not supported"},
        {"Reinterpret", "reinterpret_cast<int*> of a GameObject* is not supported"},
        {"Local", "an instance of 'Helper' other than the one its file makes is not supported"},
    };
    for (const Case& expected : cases) {
        INFO(expected.function);
        const std::vector<Value> arguments = expected.function == std::string_view("Delete") || expected.function == std::string_view("Reinterpret") ? std::vector<Value>{object} : std::vector<Value>{};
        const script::RuntimeError error = failure([&] { fixture.call(expected.function, arguments); });
        CHECK(error.fault == Fault::unsupported);
        CHECK(error.message == expected.message);
    }
}

TEST_CASE("An operator on a host struct runs the host's operator function of that name") {
    Fixture fixture;
    fixture.load(R"(
float Sum() { Vector a(1, 2, 3); Vector b(4, 6, 8); Vector c = a + b; return c.x * 100 + c.y * 10 + c.z; }
float Difference() { Vector d = Vector(4, 6, 8) - Vector(1, 2, 3); return d.x * 100 + d.y * 10 + d.z; }
float Scaled() { Vector a(1, 2, 3); Vector s = a * 2; return s.z; }
float Chained() { Vector a(1, 2, 3); return (a * 0.5f * 4.f - a).y; }
float Negated() { Vector a(1, 2, 3); Vector n = -a; return n.y; }
bool Same() { Vector a(1, 2, 3); return a == Vector(1, 2, 3) && !(a == Vector(1, 2, 4)); }
float Accumulate() { Vector a(1, 2, 3); a += Vector(1, 1, 1); a += a; return a.z; }
float Kept() { Vector a(1, 2, 3); Vector b = a; Vector c = a - b; return a.x + b.y + c.z; }
float Divided() { Vector a(1, 2, 3); Vector b = a / 2; return b.x; }
float Squared() { Vector a(1, 2, 3); Vector b = a * a; return b.x; }
float Fixed() { const Vector a(1, 2, 3); a += a; return a.x; }
bool Less() { Vector a(1, 2, 3); return a < a; }
)");
    CHECK(std::get<float>(fixture.call("Sum")) == 591.f);
    CHECK(std::get<float>(fixture.call("Difference")) == 345.f);
    CHECK(std::get<float>(fixture.call("Scaled")) == 6.f);
    CHECK(std::get<float>(fixture.call("Chained")) == 2.f);
    CHECK(std::get<float>(fixture.call("Negated")) == -2.f);
    CHECK(std::get<bool>(fixture.call("Same")));
    CHECK(std::get<float>(fixture.call("Accumulate")) == 8.f);
    CHECK(std::get<float>(fixture.call("Kept")) == 3.f);

    const script::RuntimeError divided = failure([&] { fixture.call("Divided"); });
    CHECK(divided.fault == Fault::unregistered);
    CHECK(divided.where == script::Location{10, 51});
    CHECK(divided.message == "operator '/' on (Vector, int) is not registered");
    const script::RuntimeError squared = failure([&] { fixture.call("Squared"); });
    CHECK(squared.fault == Fault::arguments);
    CHECK(squared.message == "'operator*' takes (Vector, float), not (Vector, Vector)");
    const script::RuntimeError fixed = failure([&] { fixture.call("Fixed"); });
    CHECK(fixed.fault == Fault::script);
    CHECK(fixed.message == "cannot assign to a constant");
    const script::RuntimeError less = failure([&] { fixture.call("Less"); });
    CHECK(less.fault == Fault::unregistered);
    CHECK(less.message == "operator '<' on (Vector, Vector) is not registered");
}

TEST_CASE("A host struct lent by pointer reaches a callback, which reads and writes it, and a pointer kept past the loan fails") {
    Fixture fixture;
    fixture.load(R"(
ActionCallback* gKept;
object Story : CommandScript
{
	int mOwner;
	ActionCallbackResult OnPreAction(const char *action, ActionCallback *data)
	{
		gKept = data;
		if (action == "EActionLift" && data->Parameters[0].iValue == 7 && data->Parameters[3].bValue)
		{
			mOwner = data->Owner->GetID();
			float *time = reinterpret_cast<float*>(data->Parameters[2].pValue);
			*time = (float) 6.f;
			data->Parameters[1].fValue = data->Parameters[1].fValue * 2.f;
		}
		return ACTION_CONTINUE;
	}
	char* GetSuccessComment(Mission::MissionScoring *scoring)
	{
		if (scoring->Efficiency >= 0.75f && scoring->ThingsResult < 1.f) return "good";
		return "poor";
	}
	bool OnCheckSendToTarget(Vector *pos) { Vector p = *pos; return p.x > 100.f; }
	int Owner() { return mOwner; }
	int UseKept() { return gKept->Parameters[0].iValue; }
	int WrongCast(ActionCallback *data) { int *n = reinterpret_cast<int*>(data->Parameters[2].pValue); return *n; }
};
)");
    script::Lent time(5.f);
    script::Lent data(fixture.runtime.record(fixture.test.callback));
    auto& fields = std::get<script::Record>(data.value()).store->slots;
    const Handle owner = fixture.test.world.make(fixture.test.person, "rescuer");
    fields[0] = script::Object{fixture.test.game_object, owner};
    auto& parameters = std::get<script::Array>(fields[1]).store->slots;
    const auto entry = [&](std::size_t i) -> std::vector<Value>& { return std::get<script::Record>(parameters[i]).store->slots; };
    entry(0)[0] = std::int32_t{7};
    entry(1)[1] = 1.25f;
    entry(2)[3] = time.pointer();
    entry(3)[2] = true;

    REQUIRE(std::get<std::int32_t>(fixture.call("Story", "OnPreAction", {script::text("EActionLift"), data.pointer()})) == 1);
    CHECK(std::get<std::int32_t>(fixture.call("Story", "Owner")) == static_cast<std::int32_t>(owner.index));
    CHECK(std::get<float>(time.value()) == 6.f);
    CHECK(std::get<float>(entry(1)[1]) == 2.5f);
    CHECK(std::get<std::int32_t>(fixture.call("Story", "UseKept")) == 7);

    script::Lent result(fixture.runtime.record(fixture.test.scoring));
    auto& scores = std::get<script::Record>(result.value()).store->slots;
    scores[0] = 0.8f;
    scores[1] = 0.5f;
    CHECK(text_of(fixture.call("Story", "GetSuccessComment", {result.pointer()})) == "good");
    scores[0] = 0.7f;
    CHECK(text_of(fixture.call("Story", "GetSuccessComment", {result.pointer()})) == "poor");

    Value point = fixture.runtime.record(fixture.test.vector);
    std::get<script::Record>(point).store->slots[0] = 150.f;
    const script::Lent position(point);
    CHECK(std::get<bool>(fixture.call("Story", "OnCheckSendToTarget", {position.pointer()})));

    // The float the parameter points at is no int.
    const script::RuntimeError cast = failure([&] { fixture.call("Story", "WrongCast", {data.pointer()}); });
    CHECK(cast.fault == Fault::unsupported);
    CHECK(cast.message == "reinterpret_cast<int*> of a pointer to float is not supported");
    // A pointer to another struct, and a null one.
    const script::RuntimeError wrong = failure([&] { fixture.call("Story", "GetSuccessComment", {data.pointer()}); });
    CHECK(wrong.fault == Fault::arguments);
    CHECK(wrong.message == "'Story::GetSuccessComment' takes (Mission::MissionScoring*), not (pointer)");
    const script::RuntimeError null = failure([&] { fixture.call("Story", "OnPreAction", {script::text("EActionLift"), script::Pointer{}}); });
    CHECK(null.fault == Fault::script);
    CHECK(null.message == "a null pointer is dereferenced");

    // Once the host takes the struct back, the pointer the script kept is detected, not followed.
    { const script::Lent loan(fixture.runtime.record(fixture.test.callback)); fixture.call("Story", "OnPreAction", {script::text("EActionMove"), loan.pointer()}); }
    const script::RuntimeError kept = failure([&] { fixture.call("Story", "UseKept"); });
    CHECK(kept.fault == Fault::script);
    CHECK(kept.message == "a pointer outlived the variable it pointed at");
}

TEST_CASE("A function whose body did not parse fails when called, and the rest of its file runs") {
    Fixture fixture;
    fixture.load(R"(
int Fine() { return 1; }
void Broken() { if (a) && b) { return; } }
int Caller() { Broken(); return 2; }
int Lexical() { char c = 'x'; return 3; }
)");
    REQUIRE(fixture.integer("Fine") == 1);
    const script::RuntimeError lexical = failure([&] { fixture.call("Lexical"); });
    REQUIRE(lexical.fault == Fault::unparsed);
    REQUIRE(lexical.where == script::Location{5, 26});
    REQUIRE(lexical.message == "'Lexical' does not parse: character literals are not supported");
    const script::RuntimeError broken = failure([&] { fixture.call("Caller"); });
    REQUIRE(broken.fault == Fault::unparsed);
    REQUIRE(broken.where == script::Location{3, 24});
    REQUIRE(broken.message == "'Broken' does not parse: expected an expression, found '&&'");
    REQUIRE(broken.stack.size() == 3);
    REQUIRE(broken.stack[0] == script::StackEntry{"mod:Scripts/test.script", "Broken", {3, 24}});
    REQUIRE(broken.stack[1] == script::StackEntry{"mod:Scripts/test.script", "Caller", {4, 22}});
    REQUIRE(fixture.integer("Fine") == 1);
}

// Missions 8, 9 and d01 write these, and the original runs them (inventory section 2).
TEST_CASE("Mission faults run as on the original: a '!' before a member's name fails there, a ')' too many is skipped, a declaration in a switch is no label and a char takes a string's first") {
    Fixture fixture;
    const script::Module& module = fixture.load(R"(
const char HALFWAY = "halfway";
object Story : CommandScript
{
	bool Yes() { return true; }
};
bool NotYes() { return Story.!Yes(); }
int Extra() { int x; x = (int)2.5f); return x; }
int Trigger(const char* name)
{
	int r = 0;
	switch (name)
	{
		case "gate": r = 1; break;
		const char HALFWAY: { r = 2; } break;
	}
	return r;
}
int Halfway() { return HALFWAY; }
void Throw(ActionCallback *data)
{
	char *activate = reinterpret_cast<char*>(data->Parameters[4].pValue);
	*activate = (char)1;
}
)");
    REQUIRE(module.errors().empty());
    const script::RuntimeError negated = failure([&] { fixture.call("NotYes"); });
    REQUIRE(negated.message == "method 'Story::!Yes()' is not declared or registered");
    REQUIRE(fixture.integer("Extra") == 2);
    REQUIRE(fixture.integer("Trigger", {script::text("gate")}) == 1);
    // The block after the declaration is never reached, so the name it spells matches nothing.
    REQUIRE(fixture.integer("Trigger", {script::text("halfway")}) == 0);
    REQUIRE(fixture.integer("Halfway") == 'h');

    // Mission 9 writes a char through an action parameter cast to char*.
    script::Lent activate(std::int8_t{0});
    script::Lent data(fixture.runtime.record(fixture.test.callback));
    auto& parameters = std::get<script::Array>(std::get<script::Record>(data.value()).store->slots[1]).store->slots;
    std::get<script::Record>(parameters[4]).store->slots[3] = activate.pointer();
    fixture.call("Throw", {data.pointer()});
    REQUIRE(std::get<std::int8_t>(activate.value()) == 1);
    // A parameter that points at anything but a char is still refused.
    script::Lent time(5.f);
    std::get<script::Record>(parameters[4]).store->slots[3] = time.pointer();
    const script::RuntimeError wrong = failure([&] { fixture.call("Throw", {data.pointer()}); });
    REQUIRE(wrong.fault == Fault::unsupported);
    REQUIRE(wrong.message == "reinterpret_cast<const char*> of a pointer is not supported");
}

TEST_CASE("Errors carry the script call stack, including errors raised by the host") {
    Fixture fixture;
    fixture.load(R"(
int Inner() { return Game::Refuse(); }
int Middle() { int x = 1; return Inner() + x; }
object Runner : CommandScript
{
	int Outer() { return Middle(); }
	int Nested() { return Game::Run("Middle"); }
};
)");
    const script::RuntimeError error = failure([&] { fixture.call("Runner", "Outer"); });
    REQUIRE(error.fault == Fault::host);
    REQUIRE(error.message == "refused in 'Game::Refuse'");
    const std::vector<script::StackEntry> expected{
        {"mod:Scripts/test.script", "Inner", {2, 34}},
        {"mod:Scripts/test.script", "Middle", {3, 39}},
        {"mod:Scripts/test.script", "Runner::Outer", {6, 29}},
        {"mod:Scripts/test.script", "(host)", {6, 6}},
    };
    REQUIRE(error.stack == expected);
    REQUIRE(std::string(error.what()) ==
            "mod:Scripts/test.script:2:34: refused in 'Game::Refuse'\n"
            "  in Inner at mod:Scripts/test.script:2:34\n"
            "  in Middle at mod:Scripts/test.script:3:39\n"
            "  in Runner::Outer at mod:Scripts/test.script:6:29\n"
            "  in (host) at mod:Scripts/test.script:6:6");
    // A callback the host starts from inside another continues the same stack.
    const script::RuntimeError nested = failure([&] { fixture.call("Runner", "Nested"); });
    REQUIRE(nested.stack.size() == 5);
    REQUIRE(nested.stack[3].function == "Runner::Nested");
}

TEST_CASE("Each limit stops a runaway callback with an error naming it, and the runtime stays usable") {
    script::Limits limits;
    limits.steps = 100'000;
    limits.memory = 1 << 20;
    limits.string = 256;
    Fixture fixture(limits);
    fixture.load(R"(
int Spin() { for (;;) {} return 0; }
int Forever(int n) { return Forever(n + 1); }
int Grow(int n) { int block[1000]; block[0] = n; return Grow(n + 1) + block[0]; }
int Huge() { int block[2000000000]; return block[0]; }
int Wide() { int rows[60000][60000]; return 0; }
int Long() { char name[1000]; return 0; }
int Hosted() { const char* text = Game::Text(300); return 0; }
int Padded() { System::Log("%1000d", 1); return 0; }
int Fine() { int block[10]; char name[200]; return 1; }
)");
    struct Case {
        const char* function;
        std::string message;
    };
    const std::vector<Case> cases{
        {"Spin", "the callback ran more than 100000 steps"},
        {"Forever", "script calls nest more than 64 deep"},
        {"Grow", "the callback holds more than 1048576 bytes of script values"},
        {"Huge", "the callback holds more than 1048576 bytes of script values"},
        {"Wide", "the callback holds more than 1048576 bytes of script values"},
        {"Long", "a string of 1000 bytes is longer than the limit of 256"},
        {"Hosted", "a string of 301 bytes is longer than the limit of 256"},
        {"Padded", "format field is longer than 256 bytes in 'System::Log'"},
    };
    for (const Case& expected : cases) {
        INFO(expected.function);
        const std::size_t live = fixture.runtime.live_bytes();
        std::optional<script::RuntimeError> error;
        const std::vector<Value> arguments = expected.function == std::string_view("Forever") || expected.function == std::string_view("Grow") ? std::vector<Value>{std::int32_t{0}} : std::vector<Value>{};
        const std::size_t peak = peak_heap([&] { error = failure([&] { fixture.call(expected.function, arguments); }); });
        CHECK(error->fault == Fault::limit);
        CHECK(error->message == expected.message);
        // The heap stays near the memory limit, and what the callback made is freed.
        CHECK(peak < 2 * limits.memory);
        CHECK(fixture.runtime.live_bytes() == live);
        CHECK(fixture.integer("Fine") == 1);
    }
}

TEST_CASE("Deep nesting stops at a fixed depth inside a bounded native stack") {
    script::Limits limits;
    limits.calls = 100'000;  // So that the nesting bound, not the call limit, stops the dive.
    Fixture fixture(limits);
    fixture.load(R"(
int Dive(int n)
{
	{{{{{{{{{{{{{{{{{{{{ Game::Probe(); }}}}}}}}}}}}}}}}}}}}
	if (n >= 0) return Dive(n + 1) + (n * (n + (n * (n + (n * (n + 1))))));
	return 0;
}
)");
    const char marker = 0;
    const auto base = reinterpret_cast<std::uintptr_t>(&marker);
    const script::RuntimeError error = failure([&] { fixture.call("Dive", {std::int32_t{0}}); });
    REQUIRE(error.fault == Fault::limit);
    REQUIRE(error.message == "calls, statements and expressions nest more than 512 levels deep");
    // A secondary thread on macOS has 512 KB of stack. The interpreter must use well under it.
    const std::uintptr_t used = base - fixture.test.deepest;
    INFO("native stack at the deepest probe: " << used << " bytes");
    REQUIRE(used < 256 * 1024);
}

TEST_CASE("Loading makes globals and instances in source order and records what fails without stopping") {
    Fixture fixture;
    script::Module& module = fixture.load(R"(
const int SIZE = 3;
int gTable[SIZE] = { 1, 2 };
int gBroken = Missing();
float gAfter = 2.5f;
const char* gNames[SIZE];
gNames[1] = "one";
object First : CommandScript { First() { Undeclared(); } int Get() { return 1; } };
object Second : CommandScript { int Get() { return gTable[1] + gTable[2] + SIZE; } const char* Name() { return gNames[1]; } };
class Helpers : CommandScript { int Twice(int v) { return v * 2; } };
object Third : UnknownBase { int Get() { return Helpers::Twice(gAfter); } int Base() { return BaseMethod(); } };
int ReadBroken() { return gBroken; }
)");
    REQUIRE(module.errors().size() == 2);
    REQUIRE(module.errors()[0].message == "function 'Missing()' is not declared or registered");
    REQUIRE(module.errors()[0].where == script::Location{4, 22});
    REQUIRE(module.errors()[1].message == "function 'Undeclared()' is not declared or registered");
    REQUIRE(module.errors()[1].stack.size() == 2);
    REQUIRE(module.errors()[1].stack[0].function == "First::First");
    REQUIRE(module.errors()[1].stack[1].function == "(load)");

    // An object is made only for object declarations, as the engine's rewrite does.
    REQUIRE(module.instances().size() == 3);
    REQUIRE(module.instances()[0].error);
    REQUIRE_FALSE(module.instances()[1].error);
    REQUIRE(module.instances()[2].part.handle.type == 0);
    REQUIRE(std::get<std::int32_t>(fixture.call("Second", "Get")) == 5);
    REQUIRE(text_of(fixture.call("Second", "Name")) == "one");
    REQUIRE(std::get<std::int32_t>(fixture.call("Third", "Get")) == 4);
    REQUIRE(failure([&] { fixture.call("First", "Get"); }).message == "'First' did not construct: function 'Undeclared()' is not declared or registered");
    REQUIRE(failure([&] { fixture.call("ReadBroken"); }).message.starts_with("global 'gBroken' did not initialize: "));
    REQUIRE(failure([&] { fixture.call("Third", "Base"); }).message == "function 'BaseMethod()' is not declared or registered, and base class 'UnknownBase' is not registered");

    // The host part of First was made before its constructor failed, so it is released too.
    fixture.test.log.clear();
    REQUIRE(fixture.runtime.unload(module).empty());
    REQUIRE(fixture.test.log == std::vector<std::string>{"release Second", "release First"});
    fixture.modules.clear();
    REQUIRE(fixture.runtime.live_bytes() == 0);
}

TEST_CASE("A mod's file loads in place of the base file at the same logical path") {
    TestHost test;
    script::Runtime runtime(test.host);
    const Scripts base("openem4-runtime-base"), mod("openem4-runtime-mod");
    base.write("Game/Command/move.script", "int Which() { return 1; }");
    mod.write("Game/Command/move.script", "int Which() { return 2; }");
    const std::filesystem::path both[]{mod.root, base.root};
    const std::unique_ptr<script::Module> modded = runtime.load(both, "mod:Scripts/Game/Command/move.script", 1);
    const std::unique_ptr<script::Module> plain = runtime.load(std::span(both).last(1), "mod:Scripts/Game/Command/move.script", 2);
    REQUIRE(std::get<std::int32_t>(runtime.call(*modded, "Which", {})) == 2);
    REQUIRE(std::get<std::int32_t>(runtime.call(*plain, "Which", {})) == 1);
    REQUIRE_THROWS_AS(runtime.load(both, "mod:Scripts/Game/Command/missing.script", 3), content::Error);
    REQUIRE_THROWS_AS(runtime.load(both, "mod:../outside.script", 3), content::Error);
}

TEST_CASE("An image of a module's variables restores them, with what they share, into the file loaded again") {
    Fixture fixture;
    constexpr std::string_view text = R"(
struct Pair { int a; int b; };
int gCount = 1;
int gTable[3];
int *gAt;
int *gLost;
Pair gPair;
Vector gWhere;
char gName[8] = "abc";
ActionCallback *gKept;
void Setup() { int local = 4; gLost = &local; gAt = &gTable[1]; }
int Bump() { static int sCalls = 0; sCalls++; *gAt += sCalls; gPair.b += 2; gWhere.y += 1.5f; return sCalls; }
int Read() { return gTable[1] * 100 + gPair.b * 10 + gCount; }
float Height() { return gWhere.y; }
const char *Name() { return gName; }
int Lost() { return *gLost; }
void Keep(ActionCallback *data) { gKept = data; }
)";
    script::Module& first = fixture.load(text);
    fixture.call("Setup");
    fixture.call("Bump");
    fixture.call("Bump");
    const script::Image image = fixture.runtime.image(std::array<const script::Module*, 1>{&first});
    script::Module& second = fixture.load(text);
    fixture.runtime.restore(std::array{&second}, image);
    CHECK(fixture.integer("Read") == 341);
    CHECK(std::get<float>(fixture.call("Height")) == 3.f);
    CHECK(text_of(fixture.call("Name")) == "abc");
    // The static goes on counting, and the pointer writes into the restored table.
    CHECK(fixture.integer("Bump") == 3);
    CHECK(fixture.integer("Read") == 661);
    CHECK(std::get<std::int32_t>(fixture.runtime.call(first, "Read", {})) == 341);
    CHECK(failure([&] { fixture.call("Lost"); }).message == "a pointer outlived the variable it pointed at");

    // A pointer to what only the host keeps alive is no variable an image can hold.
    const script::Lent loan(fixture.runtime.record(fixture.test.callback));
    fixture.call("Keep", {loan.pointer()});
    CHECK_THROWS_WITH(fixture.runtime.image(std::array<const script::Module*, 1>{&second}), "a script variable points at a value that no script variable holds");
    // An image of other files does not fit.
    script::Module& other = fixture.load("int gOther;", "other.script");
    CHECK_THROWS_WITH(fixture.runtime.restore(std::array{&other}, image), "mod:Scripts/other.script has no class 'Pair'");
}

// Needs a lawful installation with Los Angeles Mod v2.1. Set OPENEM4_GAME_DATA to the Data
// directory and OPENEM4_LA_MOD to the mod directory to run it.
TEST_CASE("Every installed Data and LA Mod script loads with an empty host, failing only where it needs the host") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");

    struct Totals {
        std::size_t files = 0, objects = 0, constructed = 0;
        // Load errors that are unregistered names, by what the name was used as.
        std::size_t functions = 0, names = 0, types = 0;
        std::vector<std::string> other;  // Every other load error: "file: message".
    };
    script::Host host;  // Registers nothing.
    script::Runtime runtime(host);
    const auto load_root = [&](const std::filesystem::path& root) {
        Totals totals;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "Scripts")) {
            std::string extension = entry.path().extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!entry.is_regular_file() || extension != ".script") continue;
            const std::string logical = "mod:" + std::filesystem::relative(entry.path(), root).generic_string();
            const std::unique_ptr<script::Module> module = runtime.load(std::span(&root, 1), logical, 1);
            ++totals.files;
            totals.objects += module->instances().size();
            for (const script::Module::Instance& instance : module->instances()) totals.constructed += !instance.error;
            for (const script::RuntimeError& error : module->errors()) {
                if (error.fault != Fault::unregistered) totals.other.push_back(entry.path().filename().string() + ": " + error.message);
                else if (error.message.starts_with("function '")) ++totals.functions;
                else if (error.message.starts_with("type '")) ++totals.types;
                else ++totals.names;
            }
            REQUIRE(runtime.unload(*module).empty());
        }
        return totals;
    };

    // Objects match the inventory's object declarations. Their constructors call the host
    // (SetIcon, SetCursor, SetGroupID and ACTOR_* constants), so few construct without one.
    const Totals data = load_root(data_directory);
    CHECK(data.files == 134);
    CHECK(data.objects == 137);
    CHECK(data.constructed == 2);
    CHECK(data.functions == 22);
    CHECK(data.names == 60);
    CHECK(data.types == 53);
    CHECK(data.other.empty());

    const Totals mod = load_root(mod_directory);
    CHECK(mod.files == 117);
    CHECK(mod.objects == 253);
    CHECK(mod.constructed == 8);
    CHECK(mod.functions == 187);
    CHECK(mod.names == 33);
    CHECK(mod.types == 25);
    CHECK(mod.other.empty());
    CHECK(runtime.live_bytes() == 0);
}
