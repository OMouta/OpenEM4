#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/session.hpp"
#include "game/walk.hpp"
#include "heap.hpp"
#include "jobs/scheduler.hpp"
#include "mission01.hpp"
#include "resume.hpp"
#include <DetourNavMesh.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <variant>
#include <vector>

namespace {
// A content root in the temporary directory holding scripts written for these tests.
struct Root {
    std::filesystem::path path;
    explicit Root(std::string_view name) : path(std::filesystem::temp_directory_path() / name) { std::filesystem::remove_all(path); }
    ~Root() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    void write(std::string_view name, std::string_view text) const {
        const std::filesystem::path file = path / "Scripts" / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
    }
};

// A flat map at z -782, as mission 01's ground, with a person, a vehicle and a crate.
content::E4mMap yard() {
    content::E4mMap map;
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    const auto place = [&](std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position, std::vector<std::string> commands) {
        content::E4mObject object{};
        object.type = type;
        object.id = id;
        object.name = std::move(name);
        object.prototype = "mod:Prototypes/" + object.name + ".e4p";
        object.position = position;
        object.commands = std::move(commands);
        map.objects.push_back(std::move(object));
    };
    place(16, 101, "walker", {0, 0, -782}, {"Walk", "Errand"});
    place(8, 102, "van", {500, 500, -782}, {"Walk"});
    place(2, 103, "crate", {-200, 0, -782}, {"Inspect"});
    return map;
}

// Written for these tests: a move to the clicked point as a command would make it, an errand of a
// move and two waits, and one command for each way of adding an action to a queue.
constexpr std::string_view orders = R"(
object Walk : CommandScript
{
	MoveResult mResult;
	Walk() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT); SetIcon("walk"); SetPriority(10); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID)
	{
		mResult = Commands::CheckMoveConditions(Caller, Target, childID);
		return mResult.Mode == MOVE_TO_POSITION;
	}
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, mResult.Target, true); }
};
object Errand : CommandScript
{
	Errand() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Vector(1000, 0, -782), false);
		Caller->PushActionWait(ACTION_APPEND, 1.f);
		Caller->PushActionWait(ACTION_APPEND, 2.f);
	}
};
object Newlist : CommandScript { Newlist() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 5.f); } };
object Append : CommandScript { Append() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_APPEND, 5.f); } };
object Insert : CommandScript { Insert() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_INSERT, 5.f); } };
object AfterFirst : CommandScript { AfterFirst() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_INSERTAFTERFIRST, 5.f); } };
object ReplaceFirst : CommandScript { ReplaceFirst() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_REPLACEFIRST, 5.f); } };
object Inspect : CommandScript { Inspect() { SetValidTargets(ACTOR_OBJECT); } };
)";

// Issues a command for the current time and runs it, as at a tick boundary.
void issue_now(game::Session& session, std::string_view command, std::string_view caller, float x, float y) {
    session.issue(command, caller, x, y);
    session.run_until(session.world().now_ms);
}
void issue_now(game::Session& session, std::string_view command, std::string_view caller, std::string_view target) {
    session.issue(command, caller, target);
    session.run_until(session.world().now_ms);
}

// The trace lines from index start on, each without its time stamp when stamps is false.
std::vector<std::string> lines_from(const game::World& world, std::size_t start, bool stamps = true) {
    std::vector<std::string> lines(world.trace.begin() + static_cast<std::ptrdiff_t>(start), world.trace.end());
    if (!stamps) {
        for (std::string& line : lines) line = line.substr(line.find(' ') + 1);
    }
    return lines;
}

// The actions of an object as "*1 move", "2 wait" and so on, the first that has started marked.
std::vector<std::string> queue(game::Session& session, std::string_view name) {
    std::vector<std::string> actions;
    if (const auto* held = session.world().registry.try_get<game::Actions>(session.find_object(name))) {
        for (const game::Action& action : held->queue) {
            actions.push_back((action.started ? "*" : "") + std::to_string(action.id) + (action.type == game::Action::Type::move ? " move" : " wait"));
        }
    }
    return actions;
}

game::Vec3 position(game::Session& session, std::string_view name) { return session.world().registry.get<game::Position>(session.find_object(name)).value; }
}

// Commands as Data's are set up: a move, one that runs on its own unit, a pair that share a place in
// the bar by whether the unit has a number, one kept as a mark, one for tools and one that lies about
// everything it can reach.
constexpr std::string_view bar_orders = R"(
int asked = 0;
object Go : CommandScript
{
	Go() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT); SetDeselectCaller(false); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID) { return true; }
};
object Empty : CommandScript
{
	Empty() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); SetRestrictions(RESTRICT_SELFEXECUTE); SetPriority(100); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID) { return Caller->GetID() == Target->GetID(); }
};
object Home : CommandScript
{
	Home() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); SetRestrictions(RESTRICT_SELFEXECUTE); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID) { SetPriority(Caller->GetUserData() == 7 ? 105 : 0); return true; }
};
object LampOn : CommandScript
{
	LampOn() { SetGroupID(CGROUP_LIGHT); SetGroupLeader(true); SetValidTargets(ACTOR_VEHICLE); }
	bool CheckGroupVisibility(GameObject *Caller) { return Caller->GetUserData() == 0; }
};
object LampOff : CommandScript
{
	LampOff() { SetGroupID(CGROUP_LIGHT); SetValidTargets(ACTOR_VEHICLE); }
	bool CheckGroupVisibility(GameObject *Caller) { return Caller->GetUserData() != 0; }
};
object Mark : CommandScript { Mark() { SetGroupID(29); } };
object GetAxe : CommandScript { GetAxe() { SetGroupID(CGROUP_GETEQUIPMENT); SetNeedsCarWithFlagSet(OF_HAS_FIREAXE); } };
object Take : CommandScript
{
	Take() { SetValidTargets(ACTOR_OBJECT); SetPriority(50); }
	bool CheckPossible(GameObject *Caller)
	{
		asked = asked + 1;
		Caller->SetUserData(asked);
		Game::CreateObject("mod:Prototypes/box.e4p", "made");
		Game::ExecuteCommand("Go", Caller, Caller);
		Mission::SetCounter("asked", asked);
		return asked == 1;
	}
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID) { return Target->GetType() == ACTOR_OBJECT; }
};
)";

TEST_CASE("The command bar shows what a unit can do, and asking changes nothing") {
    const Root root("openem4-game-bar");
    root.write("Game/Command/bar.script", bar_orders);
    content::E4mMap map = yard();
    map.objects[1].commands = {"Go", "Empty", "Home", "LampOn", "LampOff", "Mark", "GetAxe", "Take"};
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::Entity van = session.find_object("van"), crate = session.find_object("crate");
    const auto shown = [&] {
        std::string out;
        for (const game::Offer& offer : session.offered(van)) {
            out += (out.empty() ? "" : " ") + session.commands()[offer.command].name + (offer.possible ? "" : "-") + (offer.equipment ? "*" : "");
        }
        return out;
    };
    const auto fit = [&](const std::variant<game::Entity, game::Vec3>& target) {
        const std::optional<std::size_t> found = session.fitting(van, target, session.offered(van));
        return found ? session.commands()[*found].name : std::string();
    };
    const std::string before = session.capture();
    const std::vector<std::string> trace = session.world().trace;
    const auto executed = session.executed();
    // One lamp command shows, the mark none, and no object holds an axe.
    CHECK(shown() == "Go Empty Home LampOn GetAxe-* Take");
    CHECK(shown() == "Go Empty Home LampOn GetAxe-* Take");
    CHECK(fit(game::Vec3{100, 100, -782}) == "Go");
    CHECK(fit(crate) == "Take");
    CHECK(fit(van) == "Empty");
    CHECK(session.takes(0, van, crate));
    CHECK_FALSE(session.takes(0, van, van));
    CHECK(session.commands()[0].self_executes() == false);
    CHECK(session.commands()[1].self_executes());
    CHECK(session.capture() == before);
    CHECK(session.world().trace == trace);
    CHECK(session.executed() == executed);
    CHECK_FALSE(session.failed());
    CHECK(session.commands()[2].priority == 0);

    // Its CheckTarget raises Home above Empty, and the other lamp command shows.
    session.world().registry.emplace<game::UserData>(van, 7);
    CHECK(shown() == "Go Empty Home LampOff GetAxe-* Take");
    CHECK(fit(van) == "Home");
}

TEST_CASE("A command's callbacks run in order and its move reaches the clicked point") {
    const Root root("openem4-game-walk");
    root.write("Game/Command/orders.script", orders);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    REQUIRE(session.loads().size() == 1);
    REQUIRE(session.commands().size() == 8);
    REQUIRE(session.commands()[0].valid_targets == 3);  // ACTOR_FLOOR | ACTOR_OBJECT
    REQUIRE(session.commands()[0].icon == "walk");
    REQUIRE(session.commands()[0].priority == 10);

    const std::size_t start = session.world().trace.size();
    issue_now(session, "walk", "Walker", 300, 400);
    session.run_until(6000);
    const std::vector<std::string> expected{
        "0.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (300.00, 400.00, -782.00)",
        "0.000 enter Walk::CheckTarget(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
        "0.000 return Walk::CheckTarget = true",
        "0.000 enter Walk::PushActions(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
        "0.000 push #101 'walker' action 1 move to (300.00, 400.00, -782.00) flag true newlist queue [1]",
        "0.000 return Walk::PushActions",
        "0.050 start #101 'walker' action 1 move from (0.00, 0.00, -782.00) to (300.00, 400.00, -782.00)",
        // It starts a tick after the push, and walks 500 units at 100 units a second.
        "5.050 finish #101 'walker' action 1 move at (300.00, 400.00, -782.00)",
    };
    REQUIRE(lines_from(session.world(), start) == expected);
    REQUIRE(session.executed().at("void GameObject::PushActionMove(int, Vector, bool)") == 1);
    REQUIRE_FALSE(session.failed());

    SECTION("a command refuses a target its constructor did not name, and an unknown command is reported") {
        const std::size_t before = session.world().trace.size();
        issue_now(session, "Inspect", "walker", 0, 0);
        issue_now(session, "Fly", "walker", 0, 0);
        REQUIRE(lines_from(session.world(), before, false) == std::vector<std::string>{
                    "issue Inspect [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (0.00, 0.00, -782.00), which it does not hold",
                    "refused: the floor is not one of Inspect's valid targets",
                    "issue Fly to #101 'walker': no command of that name is loaded",
                });
        // A name no object has is looked up again when the order runs, and the order is dropped
        // if it still matches none.
        issue_now(session, "Walk", "nobody", 0, 0);
        REQUIRE(session.world().trace.back().ends_with(" order to 'nobody' dropped: 0 objects are named so"));
    }
    SECTION("an object that cannot move makes CheckTarget refuse") {
        const std::size_t before = session.world().trace.size();
        issue_now(session, "Walk", "#103", 0, 0);
        REQUIRE(lines_from(session.world(), before, false).back() == "return Walk::CheckTarget = false");
        REQUIRE(queue(session, "crate").empty());
    }
}

// Data's scripts subtract and add positions and scale a direction, a Vector times a number
// (inventory section 4).
TEST_CASE("Scripts subtract, add and scale vectors with the session's Vector operators") {
    const Root root("openem4-game-vectors");
    root.write("Game/Command/vectors.script", R"(
object Stride : CommandScript
{
	Stride() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector from = Caller->GetPosition();
		Vector step = Vector(300, 400, -782) - from;
		Caller->PushActionMove(ACTION_NEWLIST, from + step * 0.5f, false);
	}
};
object Halve : CommandScript { Halve() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vector v = Vector(2, 4, 6) / 2; } };
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    issue_now(session, "Stride", "walker", 0, 0);
    session.run_until(5000);
    REQUIRE_FALSE(session.failed());
    REQUIRE(session.world().trace.back().ends_with(" finish #101 'walker' action 1 move at (150.00, 200.00, -782.00)"));
    CHECK(session.executed().at("Vector operator-(Vector, Vector)") == 1);
    CHECK(session.executed().at("Vector operator+(Vector, Vector)") == 1);
    CHECK(session.executed().at("Vector operator*(Vector, float)") == 1);

    // No installed script divides a Vector, so the session has no operator for it.
    const std::size_t before = session.world().trace.size();
    issue_now(session, "Halve", "walker", 0, 0);
    const std::vector<std::string> lines = lines_from(session.world(), before, false);
    CHECK(std::ranges::count_if(lines, [](const std::string& line) { return line.ends_with(": operator '/' on (Vector, int) is not registered"); }) == 1);
}

// What each insertion mode does to a queue holding a started move and two waits not started, as
// the first probe run showed it on the original (inventory section 8). A start line stands for
// OnPreAction, a finish for OnPostAction and an aborted removal for OnAbortAction.
TEST_CASE("Each insertion mode changes a queue with a running move as the original does") {
    const Root root("openem4-game-modes");
    root.write("Game/Command/orders.script", orders);
    struct Case {
        const char* command;
        std::vector<std::string> queue;  // Just after the push.
        std::vector<std::string> effects;  // Trace lines after the push line, without stamps.
    };
    const std::vector<Case> cases{
        {"Newlist", {"4 wait"}, {"remove #101 'walker' action 1 move: aborted at (45.00, 0.00, -782.00)", "remove #101 'walker' action 2 wait: never started",
                                  "remove #101 'walker' action 3 wait: never started", "return Newlist::PushActions"}},
        {"Append", {"*1 move", "2 wait", "3 wait", "4 wait"}, {"return Append::PushActions"}},
        {"Insert", {"4 wait", "1 move", "2 wait", "3 wait"}, {"suspend #101 'walker' action 1 at (45.00, 0.00, -782.00)", "return Insert::PushActions"}},
        {"AfterFirst", {"*1 move", "4 wait", "2 wait", "3 wait"}, {"return AfterFirst::PushActions"}},
        // The move ends as finished, not aborted, and the wait is current without a start.
        {"ReplaceFirst", {"4 wait", "2 wait", "3 wait"}, {"finish #101 'walker' action 1 move at (45.00, 0.00, -782.00): replaced", "return ReplaceFirst::PushActions"}},
    };
    for (const Case& expected : cases) {
        INFO(expected.command);
        game::Session session({root.path}, yard(), "yard");
        session.load_commands();
        issue_now(session, "Errand", "walker", 0, 0);
        session.run_until(500);
        REQUIRE(queue(session, "walker") == std::vector<std::string>{"*1 move", "2 wait", "3 wait"});
        REQUIRE(position(session, "walker") == game::Vec3{45, 0, -782});

        const std::size_t before = session.world().trace.size();
        issue_now(session, expected.command, "walker", 0, 0);
        REQUIRE(queue(session, "walker") == expected.queue);
        const std::vector<std::string> lines = lines_from(session.world(), before, false);
        REQUIRE(lines[2].starts_with("push #101 'walker' action 4 wait 5.000 s "));
        REQUIRE(std::vector(lines.begin() + 3, lines.end()) == expected.effects);
    }

    SECTION("a suspended move starts again from where it stopped once the inserted action ends") {
        game::Session session({root.path}, yard(), "yard");
        session.load_commands();
        issue_now(session, "Errand", "walker", 0, 0);
        session.run_until(500);
        issue_now(session, "Insert", "walker", 0, 0);
        const std::size_t before = session.world().trace.size();
        session.run_until(5600);
        REQUIRE(lines_from(session.world(), before) == std::vector<std::string>{
                    "0.550 start #101 'walker' action 4 wait 5.000 s",
                    "5.550 finish #101 'walker' action 4 wait",
                    "5.600 start #101 'walker' action 1 move from (45.00, 0.00, -782.00) to (1000.00, 0.00, -782.00)",
                });
        REQUIRE(position(session, "walker") == game::Vec3{45, 0, -782});
    }
    SECTION("a wait that replaced a running move finishes when its time has run, and the waits behind it start as usual") {
        game::Session session({root.path}, yard(), "yard");
        session.load_commands();
        issue_now(session, "Errand", "walker", 0, 0);
        session.run_until(500);
        issue_now(session, "ReplaceFirst", "walker", 0, 0);
        const std::size_t before = session.world().trace.size();
        session.run_until(8700);
        REQUIRE(lines_from(session.world(), before) == std::vector<std::string>{
                    "5.550 finish #101 'walker' action 4 wait",
                    "5.600 start #101 'walker' action 2 wait 1.000 s",
                    "6.600 finish #101 'walker' action 2 wait",
                    "6.650 start #101 'walker' action 3 wait 2.000 s",
                    "8.650 finish #101 'walker' action 3 wait",
                });
        REQUIRE(position(session, "walker") == game::Vec3{45, 0, -782});
    }
}

TEST_CASE("A move replaced before arrival stops where the unit stands, and the new one starts there") {
    const Root root("openem4-game-replace");
    root.write("Game/Command/orders.script", orders);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    issue_now(session, "Walk", "walker", 1000, 0);
    session.run_until(2000);
    REQUIRE(position(session, "walker") == game::Vec3{195, 0, -782});

    const std::size_t before = session.world().trace.size();
    issue_now(session, "Walk", "walker", 0, 500);
    session.run_until(10000);
    // No callback reports the aborted move: commands have none, and the mission's are not called.
    const std::vector<std::string> expected{
        "2.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (0.00, 500.00, -782.00)",
        "2.000 enter Walk::CheckTarget(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
        "2.000 return Walk::CheckTarget = true",
        "2.000 enter Walk::PushActions(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
        "2.000 push #101 'walker' action 2 move to (0.00, 500.00, -782.00) flag true newlist queue [2]",
        "2.000 remove #101 'walker' action 1 move: aborted at (195.00, 0.00, -782.00)",
        "2.000 return Walk::PushActions",
        "2.050 start #101 'walker' action 2 move from (195.00, 0.00, -782.00) to (0.00, 500.00, -782.00)",
        // 538.5 units, reached in the step that ends at 5.4 s after the start.
        "7.450 finish #101 'walker' action 2 move at (0.00, 500.00, -782.00)",
    };
    REQUIRE(lines_from(session.world(), before) == expected);
}

// Timers due together fire in the order of their names, as on the original (inventory section 8,
// first probe run), whichever started first.
TEST_CASE("Mission timers fire in due order, then in the order of their names, and a timer started while others fire waits a step") {
    const Root root("openem4-game-timers");
    root.write("Game/Mission/story.script", R"(
object Story : MissionScript
{
	int mTicks;
	Story() { mTicks = 0; }
	void Start()
	{
		Mission::StartSingleTimer("Once", 1.5f);
		Mission::StartIntervalTimer("Tick", 1.f);
		Mission::StartSingleTimer("Also", 1.5f);
	}
	void OnTimer(const char *timer, float time)
	{
		if (timer == "Tick") { mTicks++; if (mTicks == 3) Mission::StopTimer("Tick"); }
		if (timer == "Once") Mission::StartSingleTimer("Late", 0.f);
	}
	void Update() {}
	bool OnUnitSelected(GameObject *unit) { return true; }
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_mission("mod:Scripts/Game/Mission/story.script");
    session.run_until(5000);
    const std::vector<std::string> expected{
        "0.000 load 1 mod:Scripts/Game/Mission/story.script from root 0",
        "0.000 enter Story::Story() [load 1]",
        "0.000 not called by this world: Story::OnUnitSelected",
        "0.000 enter Story::Start() [load 1]",
        "0.000 timer start 'Once' single 1.500 s due 1.500",
        "0.000 timer start 'Tick' interval 1.000 s due 1.000",
        "0.000 timer start 'Also' single 1.500 s due 1.500",
        "0.000 return Story::Start",
        // Update runs at the end of every tick; each call tracing what the one before traced is
        // taken out of the trace.
        "0.050 enter Story::Update() [load 1]",
        "0.050 return Story::Update",
        "1.000 timer fire 'Tick'",
        "1.000 enter Story::OnTimer('Tick', 1.000) [load 1]",
        "1.000 return Story::OnTimer",
        // Also was started after Once and fires before it.
        "1.500 timer fire 'Also'",
        "1.500 enter Story::OnTimer('Also', 1.500) [load 1]",
        "1.500 return Story::OnTimer",
        "1.500 timer fire 'Once'",
        "1.500 enter Story::OnTimer('Once', 1.500) [load 1]",
        "1.500 timer start 'Late' single 0.000 s due 1.500",
        "1.500 return Story::OnTimer",
        "1.550 timer fire 'Late'",
        "1.550 enter Story::OnTimer('Late', 0.000) [load 1]",
        "1.550 return Story::OnTimer",
        "2.000 timer fire 'Tick'",
        "2.000 enter Story::OnTimer('Tick', 1.000) [load 1]",
        "2.000 return Story::OnTimer",
        "3.000 timer fire 'Tick'",
        "3.000 enter Story::OnTimer('Tick', 1.000) [load 1]",
        "3.000 timer stop 'Tick'",
        "3.000 return Story::OnTimer",
    };
    REQUIRE(lines_from(session.world(), 5) == expected);
    REQUIRE(session.world().timers.empty());
    REQUIRE_FALSE(session.failed());
}

namespace {
// Written for these tests: three timers due within one tick of each other, the last due first.
constexpr std::string_view clock_mission = R"(
object Clock : MissionScript
{
	Clock() {}
	void Start()
	{
		Mission::StartSingleTimer("Late", 1.02f);
		Mission::StartSingleTimer("Early", 1.01f);
		Mission::StartSingleTimer("AtOne", 1.f);
	}
	void OnTimer(const char *timer, float time) {}
};
)";

std::vector<std::string> stamped(const std::vector<std::string>& lines, std::string_view time) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.starts_with(std::string(time) + " ")) kept.push_back(line);
    }
    return kept;
}
}

// The order session.cpp states, pinned on authored scripts. That commands come last is chosen.
TEST_CASE("At a tick boundary actions advance, then timers fire, then commands run in the order issued") {
    const Root root("openem4-game-order");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Mission/clock.script", clock_mission);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/clock.script");
    game::World& world = session.world();
    const std::size_t before = world.trace.size();
    const std::string walk = "issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor ";

    SECTION("timers due within one tick fire at its end, earliest due first") {
        session.run_until(1050);
        REQUIRE(lines_from(world, before) == std::vector<std::string>{
                    "1.000 timer fire 'AtOne'",
                    "1.000 enter Clock::OnTimer('AtOne', 1.000) [load 2]",
                    "1.000 return Clock::OnTimer",
                    "1.050 timer fire 'Early'",
                    "1.050 enter Clock::OnTimer('Early', 1.010) [load 2]",
                    "1.050 return Clock::OnTimer",
                    "1.050 timer fire 'Late'",
                    "1.050 enter Clock::OnTimer('Late', 1.020) [load 2]",
                    "1.050 return Clock::OnTimer",
                });
    }
    SECTION("a timer due at a command's time fires before the command runs") {
        session.issue("Walk", "walker", 300, 400, 1000);
        session.run_until(1000);
        const std::vector<std::string> lines = lines_from(world, before, false);
        REQUIRE(lines.size() == 9);
        REQUIRE(lines[0] == "timer fire 'AtOne'");
        REQUIRE(lines[3] == walk + "(300.00, 400.00, -782.00)");
    }
    SECTION("two commands to one unit at one time run in the order issued, the second replacing the first's move") {
        session.issue("Walk", "walker", 300, 400, 500);
        session.issue("Walk", "walker", 0, 500, 480);  // Stamped 0.500 as well, and issued second.
        session.run_until(500);
        REQUIRE(lines_from(world, before) == std::vector<std::string>{
                    "0.500 " + walk + "(300.00, 400.00, -782.00)",
                    "0.500 enter Walk::CheckTarget(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
                    "0.500 return Walk::CheckTarget = true",
                    "0.500 enter Walk::PushActions(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
                    "0.500 push #101 'walker' action 1 move to (300.00, 400.00, -782.00) flag true newlist queue [1]",
                    "0.500 return Walk::PushActions",
                    "0.500 " + walk + "(0.00, 500.00, -782.00)",
                    "0.500 enter Walk::CheckTarget(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
                    "0.500 return Walk::CheckTarget = true",
                    "0.500 enter Walk::PushActions(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
                    "0.500 push #101 'walker' action 2 move to (0.00, 500.00, -782.00) flag true newlist queue [2]",
                    "0.500 remove #101 'walker' action 1 move: never started",
                    "0.500 return Walk::PushActions",
                });
    }
    SECTION("a move that ends at a command's time finishes before the command runs; one tick earlier the command aborts it") {
        // 500 units at 100 units a second from 0.05 s: the move ends at 5.05 s.
        session.issue("Walk", "walker", 300, 400, 0);
        session.issue("Walk", "walker", 0, 500, 5050);
        session.run_until(5050);
        REQUIRE(stamped(lines_from(world, before), "5.050") == std::vector<std::string>{
                    "5.050 finish #101 'walker' action 1 move at (300.00, 400.00, -782.00)",
                    "5.050 " + walk + "(0.00, 500.00, -782.00)",
                    "5.050 enter Walk::CheckTarget(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
                    "5.050 return Walk::CheckTarget = true",
                    "5.050 enter Walk::PushActions(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
                    "5.050 push #101 'walker' action 2 move to (0.00, 500.00, -782.00) flag true newlist queue [2]",
                    "5.050 return Walk::PushActions",
                });

        game::Session early({root.path}, yard(), "yard");
        early.load_commands();
        early.issue("Walk", "walker", 300, 400, 0);
        early.issue("Walk", "walker", 0, 500, 5000);
        early.run_until(5000);
        const std::vector<std::string> lines = stamped(early.world().trace, "5.000");
        REQUIRE(lines.size() == 7);
        REQUIRE(lines[5] == "5.000 remove #101 'walker' action 1 move: aborted at (297.00, 396.00, -782.00)");
    }
}

TEST_CASE("Frames run the ticks real time makes due, pause and game speed change only the rate, and a stall drops real time, not ticks") {
    using std::chrono::milliseconds, std::chrono::nanoseconds;
    const Root root("openem4-game-frames");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Mission/beat.script", R"(
object Beat : MissionScript
{
	Beat() {}
	void Start() { Mission::StartIntervalTimer("Beat", 0.05f); }
	void OnTimer(const char *timer, float time) {}
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/beat.script");
    game::World& world = session.world();

    // 60 frames of 16,666,667 ns are a second and 20 ns: 20 ticks, one or none per frame.
    std::size_t ticks = 0;
    for (int i = 0; i < 60; ++i) ticks += session.frame(nanoseconds(16'666'667));
    REQUIRE(ticks == 20);
    REQUIRE(world.now_ms == 1000);
    session.set_speed(2);
    for (int i = 0; i < 60; ++i) ticks += session.frame(nanoseconds(16'666'667));
    REQUIRE(ticks == 60);
    REQUIRE(world.now_ms == 3000);
    REQUIRE_THROWS_AS(session.set_speed(0), std::invalid_argument);

    // Paused, nothing runs, not even a command issued meanwhile.
    session.set_paused(true);
    session.issue("Walk", "walker", 300, 400);
    const std::size_t before = world.trace.size();
    REQUIRE(session.frame(milliseconds(500)) == 0);
    REQUIRE(world.trace.size() == before);
    session.set_paused(false);
    session.set_speed(1);

    // A frame after a 2 s stall catches up 250 ms: 5 ticks, each with its timer.
    REQUIRE(session.frame(std::chrono::seconds(2)) == 5);
    REQUIRE(world.now_ms == 3250);
    const std::vector<std::string> lines = lines_from(world, before);
    REQUIRE(lines[0] == "3.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (300.00, 400.00, -782.00)");
    std::vector<std::string> fired;
    for (const std::string& line : lines) {
        if (line.ends_with("timer fire 'Beat'")) fired.push_back(line.substr(0, 5));
    }
    REQUIRE(fired == std::vector<std::string>{"3.050", "3.100", "3.150", "3.200", "3.250"});
    REQUIRE_THROWS_AS(session.issue("Walk", "walker", 0, 0, 3000), std::invalid_argument);
}

namespace {
// splitmix64, for frame intervals that are the same on every platform.
std::uint64_t mix(std::uint64_t& state) {
    std::uint64_t z = state += 0x9e3779b97f4a7c15u;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}
}

TEST_CASE("The same stamped orders give the same trace and captures at any frame rate, game speed and worker count") {
    using std::chrono::nanoseconds;
    const Root root("openem4-game-rates");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Mission/pulse.script", R"(
object Pulse : MissionScript
{
	int mCount;
	Pulse() { mCount = 0; }
	void Start() { Mission::StartIntervalTimer("Pulse", 0.7f); Mission::StartSingleTimer("Once", 2.345f); }
	void OnTimer(const char *timer, float time)
	{
		mCount++;
		if (timer == "Once") Mission::StartSingleTimer("Again", 0.3f);
		if (mCount == 12) Mission::StopTimer("Pulse");
	}
};
)");
    // The trace, and captures at 6 s and 12 s.
    struct Result {
        std::vector<std::string> trace;
        std::string middle, end;
        bool operator==(const Result&) const = default;
    };
    // Runs the scenario with route jobs on scheduler, or serial without one, driving it to a time
    // with drive(session, time).
    const auto run = [&](const std::function<void(game::Session&, std::int64_t)>& drive, jobs::Scheduler* scheduler = nullptr) {
        game::Session session({root.path}, yard(), "yard", scheduler);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/pulse.script");
        session.issue("Errand", "walker", 0, 0, 250);
        session.issue("Walk", "van", 300, -200, 1234);
        session.issue("Walk", "van", -100, 50, 1234);
        session.issue("Insert", "walker", 0, 0, 4321);
        session.issue("Walk", "walker", 600, 0, 9000);
        Result result;
        drive(session, 6000);
        REQUIRE(session.world().now_ms == 6000);
        result.middle = session.capture();
        drive(session, 12000);
        REQUIRE(session.world().now_ms == 12000);
        result.end = session.capture();
        result.trace = session.world().trace;
        return result;
    };
    const auto steady = [](nanoseconds interval, int speed) {
        return [=](game::Session& session, std::int64_t until) {
            session.set_speed(speed);
            while (session.world().now_ms < until) session.frame(interval, until);
        };
    };
    const Result reference = run([](game::Session& session, std::int64_t until) { session.run_until(until); });
    REQUIRE(std::ranges::count_if(reference.trace, [](const std::string& line) { return line.find(" suspend ") != std::string::npos; }) == 1);
    REQUIRE(std::ranges::count_if(reference.trace, [](const std::string& line) { return line.find(" timer fire ") != std::string::npos; }) == 12);
    // OnTimer has run 10 times by 6 s: 8 pulses, Once and Again.
    REQUIRE(reference.middle.find("  Pulse = {int 10; base mission 0}\n") != std::string::npos);
    REQUIRE(reference.end.find("  Pulse = {int 12; base mission 0}\n") != std::string::npos);

    // Intervals from 0.1 to 120 ms, and a 1.5 s stall every 40 frames.
    const auto irregular = [](int speed) {
        return [=](game::Session& session, std::int64_t until) {
            session.set_speed(speed);
            std::uint64_t seed = 7;
            for (int frame = 1; session.world().now_ms < until; ++frame) {
                const nanoseconds interval = frame % 40 == 0 ? nanoseconds(1'500'000'000) : nanoseconds(100'000 + mix(seed) % 120'000'000);
                session.frame(interval, until);
            }
        };
    };
    // Serial, one worker, two, and the machine's hardware threads, at 30, 60 and 144 frames a
    // second and irregular frames, at both game speeds.
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{2}, cores}) {
        jobs::Scheduler scheduler(workers);
        for (const int speed : {1, 2}) {
            INFO(workers << " workers at speed " << speed);
            CHECK(run(steady(nanoseconds(33'333'333), speed), &scheduler) == reference);
            CHECK(run(steady(nanoseconds(16'666'667), speed), &scheduler) == reference);
            CHECK(run(steady(nanoseconds(6'944'444), speed), &scheduler) == reference);
            CHECK(run(irregular(speed), &scheduler) == reference);
        }
    }

    // For comparing platforms: the hosted runs print these with the test output.
    std::string trace;
    for (const std::string& line : reference.trace) trace += line + "\n";
    std::printf("T07 digests: trace %016llx, capture at 6 s %016llx, at 12 s %016llx\n", static_cast<unsigned long long>(game::digest(trace)),
                static_cast<unsigned long long>(game::digest(reference.middle)), static_cast<unsigned long long>(game::digest(reference.end)));
}

namespace {
constexpr std::size_t crowd_size = 24;

std::string unit_name(std::size_t unit) {
    char name[16];
    std::snprintf(name, sizeof name, "unit%02zu", unit);
    return name;
}

// Persons unit00 to unit23 in a row at x = 100 i on mission 01's ground, and a crate.
content::E4mMap crowd_map() {
    content::E4mMap map = yard();
    map.objects.erase(map.objects.begin(), map.objects.begin() + 2);
    for (std::size_t unit = 0; unit < crowd_size; ++unit) {
        content::E4mObject object{};
        object.type = 16;
        object.id = static_cast<std::uint32_t>(200 + unit);
        object.name = unit_name(unit);
        object.prototype = "mod:Prototypes/unit.e4p";
        object.position = {100.0f * static_cast<float>(unit), 0, -782};
        object.commands = {"Walk"};
        map.objects.push_back(std::move(object));
    }
    return map;
}

// Holds back each unit's first route job until the test releases it, so that the jobs finish in
// an order the test chooses whatever the worker count. Unit i walks to x = 100 i.
class RouteGates {
public:
    // Open gates hold nothing, as serial mode needs: its jobs run on the thread that releases.
    explicit RouteGates(bool open) : open_(open) {}

    game::Route route(const game::RouteQuery& query) {
        const auto unit = static_cast<std::size_t>(std::lround(query.to[0] / 100));
        std::unique_lock lock(mutex_);
        Unit& held = units_[unit];
        ++asked_;
        if (held.asked++ == 0 && !open_) {
            held.arrived = true;
            changed_.notify_all();
            changed_.wait(lock, [&] { return held.released || open_; });
        }
        lock.unlock();
        return game::straight_route(query);
    }

    // Releases count of the held jobs, each finished before the next is released. Released first
    // is the waiting one that comes first in a scrambled order of units. With fewer workers than
    // jobs, only jobs that have started can be released: once a released job ends, its worker
    // starts the next job queued.
    void release(jobs::Scheduler& scheduler, const std::vector<jobs::Job>& routes, std::size_t count) {
        if (open_) return;
        for (std::size_t i = 0; i < count; ++i) {
            std::size_t unit;
            {
                std::unique_lock lock(mutex_);
                std::size_t pending = 0;
                for (std::size_t u = 0; u < crowd_size; ++u) pending += routes[u] && !units_[u].released ? 1 : 0;
                changed_.wait(lock, [&] { return held() == std::min(scheduler.workers(), pending); });
                unit = crowd_size;
                for (std::size_t u = 0; u < crowd_size; ++u) {
                    if (units_[u].arrived && !units_[u].released && (unit == crowd_size || rank(u) < rank(unit))) unit = u;
                }
                units_[unit].released = true;
            }
            changed_.notify_all();
            scheduler.wait(routes[unit]);
        }
    }

    // Waits until count jobs are held.
    void until_held(std::size_t count) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return held() == count; });
    }
    std::size_t holding() {
        const std::lock_guard lock(mutex_);
        return held();
    }
    void open() {
        {
            const std::lock_guard lock(mutex_);
            open_ = true;
        }
        changed_.notify_all();
    }
    std::size_t asked() {
        const std::lock_guard lock(mutex_);
        return asked_;
    }

private:
    struct Unit {
        std::size_t asked = 0;
        bool arrived = false, released = false;
    };
    static std::size_t rank(std::size_t unit) { return (unit * 7 + 5) % crowd_size; }
    std::size_t held() const {
        return static_cast<std::size_t>(std::ranges::count_if(units_, [](const Unit& unit) { return unit.arrived && !unit.released; }));
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::array<Unit, crowd_size> units_{};
    std::size_t asked_ = 0;
    bool open_;
};

// A crowd's session, route jobs held at gates when it has workers.
struct Crowd {
    RouteGates gates;
    jobs::Scheduler scheduler;
    game::Session session;
    std::vector<jobs::Job> routes = std::vector<jobs::Job>(crowd_size);  // The job of the route each unit asked for last.

    Crowd(const std::filesystem::path& root, std::size_t workers) : gates(workers == 0), scheduler(workers), session({root}, crowd_map(), "crowd", &scheduler) {
        session.world().router = [this](const game::RouteQuery& query) { return gates.route(query); };
        session.load_commands();
    }
    ~Crowd() { gates.open(); }

    // Orders units first to last - 1 north, and keeps the jobs of the routes they ask for when
    // their moves start, a tick later.
    void walk(std::size_t first, std::size_t last, std::int64_t at) {
        for (std::size_t unit = first; unit < last; ++unit) session.issue("Walk", unit_name(unit), 100.0f * static_cast<float>(unit), 1000, at);
        session.run_until(at + 50);
        for (std::size_t unit = first; unit < last; ++unit) {
            routes[unit] = session.world().registry.get<game::Actions>(session.find_object(unit_name(unit))).queue.front().requested->job;
        }
    }
};

struct Outcome {
    std::vector<std::string> trace;
    std::string capture;
    bool operator==(const Outcome&) const = default;
};
}

// Many routes asked for in one tick, their jobs finishing in a scrambled order. The topology changes
// after the first twelve are asked for: six of their jobs finish before the change and six while
// the simulation is at the boundary that would apply them. The jobs of the other twelve finish
// while the simulation waits at theirs.
TEST_CASE("Routes apply at the boundary after they are asked for, in spawn order whatever order their jobs finish in, and stale ones are discarded") {
    const Root root("openem4-game-crowd");
    root.write("Game/Command/orders.script", orders);
    const auto run = [&](std::size_t workers) {
        Crowd crowd(root.path, workers);
        crowd.walk(0, 12, 1000);
        crowd.gates.release(crowd.scheduler, crowd.routes, 6);
        game::remove_object(crowd.session.world(), crowd.session.find_object("crate"));
        std::thread stale([&] { crowd.gates.release(crowd.scheduler, crowd.routes, 6); });
        crowd.session.run_until(1100);
        stale.join();
        crowd.walk(12, crowd_size, 1100);
        std::thread rest([&] { crowd.gates.release(crowd.scheduler, crowd.routes, 12); });
        crowd.session.run_until(1200);
        const std::string applied = crowd.session.capture();
        rest.join();
        // Steps of 5 units show that the first routes were applied at 1.1 s and the rest at 1.2 s.
        for (std::size_t unit = 0; unit < crowd_size; ++unit) {
            CHECK(position(crowd.session, unit_name(unit)) == game::Vec3{100.0f * static_cast<float>(unit), unit < 12 ? 15.0f : 5.0f, -782});
        }
        crowd.session.run_until(6200);
        for (std::size_t unit = 0; unit < crowd_size; ++unit) {
            CHECK(position(crowd.session, unit_name(unit)) == game::Vec3{100.0f * static_cast<float>(unit), unit < 12 ? 515.0f : 505.0f, -782});
        }
        CHECK(crowd.gates.asked() == crowd_size + 12);
        return Outcome{crowd.session.world().trace, applied + crowd.session.capture()};
    };
    const Outcome reference = run(0);
    // The first twelve asked before the crate went, and are asked for again at the boundary.
    std::vector<std::string> discarded;
    for (const std::string& line : reference.trace) {
        if (line.find(" discard ") != std::string::npos) discarded.push_back(line);
    }
    REQUIRE(discarded.size() == 12);
    REQUIRE(discarded.front() == "1.100 discard route for #200 'unit00' action 1: the topology changed since it was asked for; asking again");
    REQUIRE(discarded.back() == "1.100 discard route for #211 'unit11' action 12: the topology changed since it was asked for; asking again");
    REQUIRE_FALSE(std::ranges::any_of(reference.trace, [](const std::string& line) { return line.find(" error ") != std::string::npos; }));

    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, crowd_size}) {
        INFO(workers << " workers");
        CHECK(run(workers) == reference);
    }
}

TEST_CASE("Unloading a world discards its routes and cancels their jobs without waiting for the ones running") {
    const Root root("openem4-game-crowd-unload");
    root.write("Game/Command/orders.script", orders);
    // The unload's trace lines, and the next world's trace and capture.
    const auto run = [&](std::size_t workers) {
        Crowd crowd(root.path, workers);
        crowd.walk(0, 12, 1000);
        crowd.gates.release(crowd.scheduler, crowd.routes, 4);
        // Of the eight jobs left, as many as there are workers have started and are held.
        const std::size_t running = workers == 0 ? 0 : std::min<std::size_t>(workers, 8);
        crowd.gates.until_held(running);
        game::World& world = crowd.session.world();
        const std::size_t before = world.trace.size();
        crowd.session.unload_world();
        const std::vector<std::string> unloaded(world.trace.begin() + static_cast<std::ptrdiff_t>(before), world.trace.end());
        REQUIRE(crowd.gates.holding() == running);  // Unloading did not wait for them.
        crowd.gates.open();
        std::size_t cancelled = 0;
        for (std::size_t unit = 0; unit < 12; ++unit) {
            try {
                crowd.scheduler.wait(crowd.routes[unit]);
            } catch (const jobs::Cancelled&) {
                ++cancelled;
            }
        }
        CHECK(cancelled == (workers == 0 ? 0 : 8 - running));

        crowd.session.load_world({root.path}, crowd_map(), "crowd");
        crowd.session.load_commands();
        crowd.walk(0, crowd_size, 1000);
        crowd.session.run_until(6000);
        return std::pair{unloaded, Outcome{world.trace, crowd.session.capture()}};
    };
    const auto [unloaded, next] = run(0);
    REQUIRE(unloaded.size() == 13);
    REQUIRE(unloaded[0] == "1.050 unload 1 mod:Scripts/Game/Command/orders.script");
    REQUIRE(unloaded[1] == "1.050 discard route for #200 'unit00' action 1: the world is unloading");
    REQUIRE(unloaded[12] == "1.050 discard route for #211 'unit11' action 12: the world is unloading");

    // Nothing of the unloaded world reaches the next: it plays as a fresh session does.
    game::Session fresh({root.path}, crowd_map(), "crowd");
    fresh.load_commands();
    for (std::size_t unit = 0; unit < crowd_size; ++unit) fresh.issue("Walk", unit_name(unit), 100.0f * static_cast<float>(unit), 1000, 1000);
    fresh.run_until(6000);
    REQUIRE(next == Outcome{fresh.world().trace, fresh.capture()});

    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, crowd_size}) {
        INFO(workers << " workers");
        CHECK(run(workers) == std::pair{unloaded, next});
    }
}

TEST_CASE("A capture writes what scripts can observe in a fixed order, and handles as what they name") {
    const Root root("openem4-game-capture");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/keep.script", R"(
GameObject *gKept;
object Keep : CommandScript { Keep() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { static int sTimes; sTimes++; gKept = Caller; } };
)");
    root.write("Game/Mission/clock.script", clock_mission);
    const auto play = [&](game::Session& session) {
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/clock.script");
        session.issue("Errand", "walker", 0, 0, 0);
        session.issue("Keep", "van", 0, 0, 0);
        session.issue("Walk", "walker", 0, 0, 1500);
        session.run_until(1000);
    };
    game::Session session({root.path}, yard(), "yard");
    play(session);
    const std::string capture = session.capture();
    std::vector<std::string> lines;
    for (std::size_t start = 0; start < capture.size();) {
        const std::size_t end = capture.find('\n', start);
        lines.push_back(capture.substr(start, end - start));
        start = end + 1;
    }
    // 100 and 400 units a second; the walker 100 units along its errand to (1000, 0, -782).
    CHECK(lines[0] == "time 1000 step 50 speeds 42c80000 43c80000");
    CHECK(lines[1] == "next spawn 4 id 104 action 4 timer 4");
    CHECK(lines[2] == "money 0");
    CHECK(lines[3] == "entity 0 floor #0 '' '' at 00000000 00000000 00000000");
    CHECK(lines[4] == "entity 1 person #101 'walker' 'mod:Prototypes/walker.e4p' at 42be0000 00000000 c4438000 commands 'Walk' 'Errand'");
    CHECK(lines[5] == "  action 1 move to 447a0000 00000000 c4438000 flag false started 50 from 00000000 00000000 c4438000");
    CHECK(lines[6] == "  action 2 wait 1000");
    CHECK(lines[8] == "entity 2 vehicle #102 'van' 'mod:Prototypes/van.e4p' at 43fa0000 43fa0000 c4438000 commands 'Walk'");
    CHECK(lines[10] == "timer 1 'Late' due 1020 period 1020 single");
    CHECK(lines[11] == "timer 2 'Early' due 1010 period 1010 single");
    CHECK(lines[12] == "selection");
    CHECK(lines[13] == "pending 1500 'Walk' caller 1 at 00000000 00000000 c4438000");
    CHECK(lines[14] == "command 0 'Keep' load 1 targets 1 priority 0");
    CHECK(lines[15] == "command 1 'Walk' load 2 targets 3 priority 10");
    CHECK(std::ranges::count(lines, "  gKept = GameObject spawn 2") == 1);
    CHECK(std::ranges::count(lines, "  static sTimes 3:150 = int 1") == 1);
    CHECK(std::ranges::count(lines, "  Keep = {; base command 0}") == 1);

    // Deleting the van leaves the kept handle stale.
    game::remove_object(session.world(), session.find_object("van"));
    CHECK(session.capture().find("  gKept = GameObject stale\n") != std::string::npos);

    // A world loaded again under a new generation, run the same way, captures the same bytes:
    // identifier slots and generations are not written.
    session.load_world({root.path}, yard(), "yard");
    play(session);
    CHECK(session.capture() == capture);
    game::Session fresh({root.path}, yard(), "yard");
    play(fresh);
    CHECK(fresh.capture() == capture);
}

// The original's script ends at the error and keeps what it did before it (third probe run).
TEST_CASE("A callback that fails keeps the action it pushed before failing, and the game goes on") {
    const Root root("openem4-game-failures");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/faults.script", R"(
GameObject *gKept;
object Keep : CommandScript { Keep() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept = Caller; } };
object Broken : CommandScript
{
	Broken() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); Helper(); }
	void Helper() { if (gKept) && gKept) {} }
};
object Unregistered : CommandScript { Unregistered() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); Caller->PushActionFly(ACTION_APPEND); } };
object WrongArguments : CommandScript { WrongArguments() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); Caller->PushActionWait(ACTION_APPEND, "soon"); } };
object Stale : CommandScript { Stale() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); gKept->PushActionWait(ACTION_APPEND, 1.f); } };
object Null : CommandScript { Null() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject *none; Caller->PushActionWait(ACTION_NEWLIST, 9.f); none->PushActionWait(ACTION_APPEND, 1.f); } };
object BadMode : CommandScript { BadMode() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); Caller->PushActionWait(7, 1.f); } };
object Endless : CommandScript { Endless() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 9.f); for (;;) {} } };
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    issue_now(session, "Keep", "van", 0, 0);
    game::remove_object(session.world(), session.find_object("van"));
    issue_now(session, "Walk", "walker", 1000, 0);
    session.run_until(1000);

    struct Case {
        const char* command;
        std::string error;  // The first error line, without its stamp.
    };
    const std::vector<Case> cases{
        {"Broken", "error mod:Scripts/Game/Command/faults.script:8:29: 'Broken::Helper' does not parse: expected an expression, found '&&'"},
        {"Unregistered", "error mod:Scripts/Game/Command/faults.script:10:221: method 'GameObject::PushActionFly(int)' is not registered"},
        {"WrongArguments", "error mod:Scripts/Game/Command/faults.script:11:226: 'GameObject::PushActionWait' takes (int, float), not (int, const char*)"},
        // The handle is the EnTT identifier: the van's slot, and EnTT's first version, 0.
        {"Stale", "error mod:Scripts/Game/Command/faults.script:12:207: a Vehicle handle (slot 2, generation 0) no longer names an object"},
        {"Null", "error mod:Scripts/Game/Command/faults.script:13:222: the object is null in 'GameObject::PushActionWait'"},
        {"BadMode", "error mod:Scripts/Game/Command/faults.script:14:212: insertion mode 7 is not an ACTION_* constant in 'GameObject::PushActionWait'"},
        {"Endless", "error mod:Scripts/Game/Command/faults.script:15:199: the callback ran more than 10000000 steps"},
    };
    for (const Case& expected : cases) {
        INFO(expected.command);
        const std::size_t before = session.world().trace.size();
        issue_now(session, expected.command, "walker", 0, 0);
        const std::vector<std::string> lines = lines_from(session.world(), before, false);
        const auto error = std::ranges::find_if(lines, [](const std::string& line) { return line.starts_with("error "); });
        REQUIRE(error != lines.end());
        CHECK(*error == expected.error);
        CHECK(lines.back().starts_with("error   in (host) at mod:Scripts/Game/Command/faults.script:"));
        CHECK(queue(session, "walker") == std::vector<std::string>{std::to_string(&expected - cases.data() + 2) + " wait"});
    }
    REQUIRE(session.failed());
    session.run_until(11000);
    REQUIRE(position(session, "walker") == game::Vec3{95, 0, -782});
    REQUIRE(queue(session, "walker").empty());
}

TEST_CASE("A handle kept across a delete does not name the entity that reuses its slot") {
    const Root root("openem4-game-reuse");
    root.write("Game/Command/keep.script", R"(
GameObject *gKept;
object Keep : CommandScript { Keep() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept = Caller; } };
object Use : CommandScript { Use() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept->PushActionWait(ACTION_NEWLIST, 1.f); } };
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    issue_now(session, "Keep", "van", 0, 0);
    game::World& world = session.world();
    const game::Entity van = session.find_object("van");
    game::remove_object(world, van);
    const game::Entity truck = game::spawn(world, {.kind = game::Kind::vehicle, .map_id = 104, .name = "truck"}, {0, 0, -782}, {});
    REQUIRE(entt::to_entity(truck) == entt::to_entity(van));
    REQUIRE(entt::to_version(truck) == entt::to_version(van) + 1);

    const std::size_t before = world.trace.size();
    issue_now(session, "Use", "walker", 0, 0);
    const std::vector<std::string> lines = lines_from(world, before, false);
    REQUIRE(lines[2] == "error mod:Scripts/Game/Command/keep.script:4:158: a Vehicle handle (slot 2, generation 0) no longer names an object");
    REQUIRE_FALSE(world.registry.all_of<game::Actions>(truck));
    REQUIRE(session.find_object("truck") == truck);
}

TEST_CASE("Unloading a world releases what it held, and repeated loads leave the heap level") {
    const Root root("openem4-game-lifetime");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Mission/story.script", R"(
object Story : MissionScript
{
	Story() {}
	~Story() { Mission::StopTimer("Tick"); }
	void Start() { Mission::StartIntervalTimer("Tick", 1.f); }
	void OnTimer(const char *timer, float time) {}
};
)");
    game::Session session({root.path}, yard(), "yard");
    const auto play = [&] {
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/story.script");
        issue_now(session, "Errand", "walker", 0, 0);
        session.run_until(1500);
    };
    play();
    const game::Entity walker = session.find_object("walker");
    const script::Handle part = session.loads()[0].module->instances()[0].part.handle;
    const std::uint64_t generation = session.generation();
    game::World& world = session.world();
    REQUIRE(world.registry.all_of<game::Actions>(walker));
    REQUIRE(world.timers.size() == 1);

    session.unload_world();
    REQUIRE(session.generation() == generation + 1);
    // The mission's destructor ran before the world went.
    REQUIRE(lines_from(world, world.trace.size() - 3) == std::vector<std::string>{
                "1.500 unload 2 mod:Scripts/Game/Mission/story.script",
                "1.500 timer stop 'Tick'",
                "1.500 unload 1 mod:Scripts/Game/Command/orders.script",
            });
    REQUIRE(session.loads().empty());
    REQUIRE(session.commands().empty());
    REQUIRE(world.registry.storage<game::Entity>().free_list() == 0);
    REQUIRE(world.registry.storage<game::Actions>().empty());
    REQUIRE(world.spawned.empty());
    REQUIRE(world.names.empty());
    REQUIRE(world.timers.empty());
    REQUIRE(world.now_ms == 0);
    REQUIRE_THROWS_WITH(session.find_object("walker"), "0 objects are named 'walker'");

    // The next world reuses the slots under new versions, and numbers its commands again under
    // its own generation, so nothing kept from the last one names anything in it.
    session.load_world({root.path}, yard(), "yard");
    REQUIRE(session.generation() == generation + 2);
    REQUIRE(world.trace.front() == "0.000 map yard: 3 objects, 1 persons, 1 vehicles, 0 houses");
    play();
    const game::Entity walker_again = session.find_object("walker");
    const script::Handle part_again = session.loads()[0].module->instances()[0].part.handle;
    REQUIRE(walker_again != walker);
    REQUIRE_FALSE(world.registry.valid(walker));
    REQUIRE(part_again.index == part.index);
    REQUIRE(part_again.generation != part.generation);

    // The heap after each unload is where the first left it.
    std::vector<std::ptrdiff_t> heap;
    heap.reserve(20);
    for (int i = 0; i < 20; ++i) {
        session.unload_world();
        heap.push_back(heap_in_use);
        session.load_world({root.path}, yard(), "yard");
        play();
    }
    CHECK(heap == std::vector<std::ptrdiff_t>(heap.size(), heap.front()));
}

TEST_CASE("A mod's command file is read again in place of the base file, and the first definition of a name answers") {
    const Root mod("openem4-game-mod"), base("openem4-game-base");
    base.write("Game/Command/walk.script", "object Walk : CommandScript { Walk() { SetValidTargets(ACTOR_FLOOR); SetIcon(\"base\"); } };");
    base.write("Game/Command/shared.script", "object Shared : CommandScript { Shared() { SetIcon(\"base\"); } };");
    base.write("Game/Command/wait.script", "object Pause : CommandScript { Pause() { SetIcon(\"base\"); } };");
    mod.write("Game/Command/Walk.script", R"(
object Walk : CommandScript
{
	Walk() { SetValidTargets(ACTOR_FLOOR); SetIcon("mod"); }
	bool CheckPossible(GameObject *Caller) { return !Caller->HasCommand("DummyBusy"); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 1.f); }
};
)");
    mod.write("Game/Command/other.script", "object shared : CommandScript { shared() { SetIcon(\"mod\"); } };");
    game::Session session({mod.path, base.path}, yard(), "yard");
    session.load_commands();
    std::vector<std::string> loads;
    for (const game::Load& load : session.loads()) loads.push_back(load.logical + " " + std::to_string(load.root));
    REQUIRE(loads == std::vector<std::string>{
                "mod:Scripts/Game/Command/other.script 0",
                "mod:Scripts/Game/Command/Walk.script 0",
                "mod:Scripts/Game/Command/shared.script 1",
                "mod:Scripts/Game/Command/wait.script 1",
                "mod:Scripts/Game/Command/walk.script 0",
            });
    std::vector<std::string> duplicates;
    for (const std::string& line : session.world().trace) {
        if (line.find(" duplicate ") != std::string::npos) duplicates.push_back(line.substr(6));
    }
    REQUIRE(duplicates == std::vector<std::string>{
                "duplicate Shared [load 3]: shared [load 1] keeps the name",
                "duplicate Walk [load 5]: Walk [load 2] keeps the name",
            });

    const std::size_t before = session.world().trace.size();
    issue_now(session, "Walk", "walker", 0, 0);
    REQUIRE(lines_from(session.world(), before, false) == std::vector<std::string>{
                "issue Walk [load 2 mod:Scripts/Game/Command/Walk.script from root 0] to #101 'walker' at floor (0.00, 0.00, -782.00)",
                "enter Walk::CheckPossible(#101 'walker') [load 2]",
                "return Walk::CheckPossible = true",
                "enter Walk::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "push #101 'walker' action 1 wait 1.000 s newlist queue [1]",
                "return Walk::PushActions",
            });
}

TEST_CASE("Scripts load only through the content resolver") {
    const Root root("openem4-game-paths");
    root.write("Game/Mission/story.script", "object Story : MissionScript { };");
    game::Session session({root.path}, yard(), "yard");
    REQUIRE_THROWS_AS(session.load_mission("mod:Scripts/../../outside.script"), content::Error);
    REQUIRE_THROWS_AS(session.load_mission("C:/Windows/win.ini"), content::Error);
    REQUIRE_THROWS_AS(session.load_mission("mod:Scripts/Game/Mission/missing.script"), content::Error);
    REQUIRE(session.loads().empty());
    session.load_mission("mod:Scripts/Game/Mission/story.script");
    REQUIRE(session.loads().size() == 1);
}

namespace {
// Written for these tests: commands that delete, create and command objects through the engine
// functions. Rest sets no valid targets, as the Dummy commands that scripts issue set none.
constexpr std::string_view rules = R"(
GameObject *gKept;
GameObject gMade;
object Keep : CommandScript { Keep() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept = Caller; } };
object KeepTarget : CommandScript { KeepTarget() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept = (GameObject*)Target; } };
object Use : CommandScript { Use() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKept->PushActionWait(ACTION_APPEND, 1.f); } };
object UseMade : CommandScript { UseMade() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gMade.PushActionWait(ACTION_APPEND, 1.f); } };
object Take : CommandScript { Take() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::RemoveGameObject((GameObject*)Target); } };
object Vanish : CommandScript { Vanish() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::RemoveGameObject(Caller); } };
object Make : CommandScript { Make() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gMade = Game::CreateObject("mod:Prototypes/box.e4p", "box"); } };
object Rest : CommandScript { void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 2.f); } };
object Send : CommandScript { Send() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::ExecuteCommand("Rest", (GameObject*)Target, Caller); } };
object Fetch : CommandScript
{
	Fetch() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionWait(ACTION_NEWLIST, 1.f);
		Caller->PushActionExecuteCommand(ACTION_APPEND, "Take", Target, 3, false);
		Caller->PushActionWait(ACTION_APPEND, 1.f);
	}
};
object Leave : CommandScript
{
	Leave() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionWait(ACTION_NEWLIST, 1.f);
		Caller->PushActionDeleteOwner(ACTION_APPEND);
		Caller->PushActionWait(ACTION_APPEND, 1.f);
	}
};
)";

std::size_t count_lines(const std::vector<std::string>& lines, std::string_view word) {
    return static_cast<std::size_t>(std::ranges::count_if(lines, [&](const std::string& line) { return line.find(word) != std::string::npos; }));
}

// text with its one occurrence of from replaced by to.
std::string replaced(std::string text, std::string_view from, std::string_view to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}
}

TEST_CASE("Scripts delete, create and command objects, and a command a script issues runs only its PushActions, inside the call or action issuing it") {
    const Root root("openem4-game-rules");
    root.write("Game/Command/rules.script", rules);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    game::World& world = session.world();
    const std::size_t before = world.trace.size();
    const std::string from = " [load 1 mod:Scripts/Game/Command/rules.script from root 0] to ";
    session.issue("Fetch", "walker", "crate", 0);
    session.issue("Send", "walker", "van", 0);
    session.run_until(2200);
    REQUIRE(lines_from(world, before) == std::vector<std::string>{
                "0.000 issue Fetch" + from + "#101 'walker' at #103 'crate', which it does not hold",
                "0.000 enter Fetch::PushActions(#101 'walker', #103 'crate', 0) [load 1]",
                "0.000 push #101 'walker' action 1 wait 1.000 s newlist queue [1]",
                "0.000 push #101 'walker' action 2 execute Take on #103 'crate' child 3 flag false append queue [1 2]",
                "0.000 push #101 'walker' action 3 wait 1.000 s append queue [1 2 3]",
                "0.000 return Fetch::PushActions",
                "0.000 issue Send" + from + "#101 'walker' at #102 'van', which it does not hold",
                "0.000 enter Send::PushActions(#101 'walker', #102 'van', 0) [load 1]",
                // Rest sets no valid targets and runs anyway, inside the call: a script issued it.
                "0.000 issue Rest" + from + "#102 'van' at #101 'walker' child 0 from a script, which it does not hold",
                "0.000 enter Rest::PushActions(#102 'van', #101 'walker', 0) [load 1]",
                "0.000 push #102 'van' action 4 wait 2.000 s newlist queue [4]",
                "0.000 return Rest::PushActions",
                "0.000 return Send::PushActions",
                "0.050 start #101 'walker' action 1 wait 1.000 s",
                "0.050 start #102 'van' action 4 wait 2.000 s",
                "1.050 finish #101 'walker' action 1 wait",
                // The command runs inside the execute action, which ends when it returns; the wait
                // behind it starts in the next tick.
                "1.100 start #101 'walker' action 2 execute Take on #103 'crate' child 3 flag false",
                "1.100 issue Take" + from + "#101 'walker' at #103 'crate' child 3 from a script, which it does not hold",
                "1.100 enter Take::PushActions(#101 'walker', #103 'crate', 3) [load 1]",
                "1.100 delete #103 'crate'",
                "1.100 return Take::PushActions",
                "1.100 finish #101 'walker' action 2 execute",
                "1.150 start #101 'walker' action 3 wait 1.000 s",
                "2.050 finish #102 'van' action 4 wait",
                "2.150 finish #101 'walker' action 3 wait",
            });

    // The van keeps itself, queues its own deletion, and goes at 3.3 s with the wait behind it.
    const game::Entity van = session.find_object("van");
    session.issue("Keep", "van", 0, 0);
    session.issue("Leave", "van", 0, 0);
    session.issue("Make", "walker", 0, 0, 3300);
    session.issue("Use", "walker", 0, 0, 3300);
    const std::size_t middle = world.trace.size();
    session.run_until(3300);
    std::vector<std::string> lines = lines_from(world, middle, false);
    REQUIRE(lines[16].starts_with("prototype mod:Prototypes/box.e4p gives no commands: 'mod:Prototypes/box.e4p' not found"));
    lines.erase(lines.begin() + 16);
    REQUIRE(std::vector(lines.begin() + 9, lines.end()) == std::vector<std::string>{
                "start #102 'van' action 5 wait 1.000 s",
                "finish #102 'van' action 5 wait",
                "start #102 'van' action 6 delete owner",
                "delete #102 'van'",
                "remove #102 'van' action 7 wait: never started",
                "issue Make" + from + "#101 'walker' at floor (0.00, 0.00, -782.00), which it does not hold",
                "enter Make::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 1]",
                // A created object stands where the original puts one (inventory section 8).
                "create #104 'box' from mod:Prototypes/box.e4p at (-65500.00, 65500.00, -65500.00)",
                "return Make::PushActions",
                "issue Use" + from + "#101 'walker' at floor (0.00, 0.00, -782.00), which it does not hold",
                "enter Use::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 1]",
                // The box took the van's slot; the van's handle names nothing.
                "error mod:Scripts/Game/Command/rules.script:6:158: a Vehicle handle (slot 2, generation 0) no longer names an object",
                "error   in Use::PushActions at mod:Scripts/Game/Command/rules.script:6:158",
                "error   in (host) at mod:Scripts/Game/Command/rules.script:6:75",
            });
    const game::Entity box = session.find_object("box");
    REQUIRE(entt::to_entity(box) == entt::to_entity(van));
    REQUIRE(entt::to_version(box) == entt::to_version(van) + 1);
    REQUIRE(session.executed().at("void GameObject::PushActionDeleteOwner(int)") == 1);
    REQUIRE(session.executed().at("void GameObject::PushActionExecuteCommand(int, const char*, Actor*, int, bool)") == 1);
    REQUIRE(session.executed().at("void Game::ExecuteCommand(const char*, GameObject*, Actor*)") == 1);
    REQUIRE(session.executed().at("void Game::RemoveGameObject(GameObject*)") == 1);
    REQUIRE(session.executed().at("GameObject Game::CreateObject(const char*, const char*)") == 1);
}

// As the first probe run showed on the original (inventory section 8): Game::ExecuteCommand runs
// the command's PushActions inside the call, also from another command's PushActions, the name
// compared without case; an execute action runs it while it is the current action, which an
// ACTION_NEWLIST pushed from there leaves in the list. CheckPossible and CheckTarget do not run.
TEST_CASE("A command a script issues runs its PushActions alone, inside the call that issues it or the execute action that carries it") {
    const Root root("openem4-game-issue");
    root.write("Game/Command/issue.script", R"(
object Inner : CommandScript
{
	bool CheckPossible(GameObject *Caller) { return false; }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID) { return false; }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 1.f); }
};
object Outer : CommandScript
{
	Outer() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Vector(1000, 0, -782), false);
		Game::ExecuteCommand("inner", Caller, Caller);
		Caller->PushActionWait(ACTION_APPEND, 0.5f);
	}
};
object Later : CommandScript
{
	Later() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionExecuteCommand(ACTION_NEWLIST, "Inner", Caller, 7, false); }
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    game::World& world = session.world();
    const std::size_t before = world.trace.size();
    const std::string from = " [load 1 mod:Scripts/Game/Command/issue.script from root 0] to #101 'walker' at ";
    session.issue("Outer", "walker", 0, 0, 0);
    session.issue("Later", "walker", 0, 0, 1650);
    session.run_until(2750);
    REQUIRE(lines_from(world, before) == std::vector<std::string>{
                "0.000 issue Outer" + from + "floor (0.00, 0.00, -782.00), which it does not hold",
                "0.000 enter Outer::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "0.000 push #101 'walker' action 1 move to (1000.00, 0.00, -782.00) flag false newlist queue [1]",
                // The inner command's new list removes the move, and the outer's wait follows its wait.
                "0.000 issue Inner" + from + "#101 'walker' child 0 from a script, which it does not hold",
                "0.000 enter Inner::PushActions(#101 'walker', #101 'walker', 0) [load 1]",
                "0.000 push #101 'walker' action 2 wait 1.000 s newlist queue [2]",
                "0.000 remove #101 'walker' action 1 move: never started",
                "0.000 return Inner::PushActions",
                "0.000 push #101 'walker' action 3 wait 0.500 s append queue [2 3]",
                "0.000 return Outer::PushActions",
                "0.050 start #101 'walker' action 2 wait 1.000 s",
                "1.050 finish #101 'walker' action 2 wait",
                "1.100 start #101 'walker' action 3 wait 0.500 s",
                "1.600 finish #101 'walker' action 3 wait",
                "1.650 issue Later" + from + "floor (0.00, 0.00, -782.00), which it does not hold",
                "1.650 enter Later::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.650 push #101 'walker' action 4 execute Inner on #101 'walker' child 7 flag false newlist queue [4]",
                "1.650 return Later::PushActions",
                // The execute action stays through the new list its command pushes, and ends in the
                // tick it started; the wait starts in the next.
                "1.700 start #101 'walker' action 4 execute Inner on #101 'walker' child 7 flag false",
                "1.700 issue Inner" + from + "#101 'walker' child 7 from a script, which it does not hold",
                "1.700 enter Inner::PushActions(#101 'walker', #101 'walker', 7) [load 1]",
                "1.700 push #101 'walker' action 5 wait 1.000 s newlist queue [*4 5]",
                "1.700 return Inner::PushActions",
                "1.700 finish #101 'walker' action 4 execute",
                "1.750 start #101 'walker' action 5 wait 1.000 s",
                "2.750 finish #101 'walker' action 5 wait",
            });
    REQUIRE_FALSE(session.failed());
}

TEST_CASE("A callback that fails keeps the objects it deleted and created and the commands it issued before failing") {
    const Root root("openem4-game-rules-fail");
    root.write("Game/Command/rules.script", std::string(rules) + R"(
object Failing : CommandScript
{
	Failing() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Game::RemoveGameObject(gKept);
		gMade = Game::CreateObject("mod:Prototypes/box.e4p", "box");
		Game::ExecuteCommand("Rest", Caller, Caller);
		Caller->PushActionDeleteOwner(ACTION_APPEND);
		gMade.PushActionWait(ACTION_NEWLIST, 1.f);
		gKept->PushActionWait(ACTION_NEWLIST, 1.f);
	}
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    game::World& world = session.world();
    const game::Entity crate = session.find_object("crate");
    issue_now(session, "KeepTarget", "walker", "crate");

    const std::size_t before = world.trace.size();
    issue_now(session, "Failing", "walker", 0, 0);
    std::vector<std::string> lines = lines_from(world, before, false);
    REQUIRE(lines[3].starts_with("prototype mod:Prototypes/box.e4p gives no commands: "));
    lines.erase(lines.begin() + 3);
    REQUIRE(std::vector(lines.begin() + 2, lines.end()) == std::vector<std::string>{
                "delete #103 'crate'",
                "create #104 'box' from mod:Prototypes/box.e4p at (-65500.00, 65500.00, -65500.00)",
                "issue Rest [load 1 mod:Scripts/Game/Command/rules.script from root 0] to #101 'walker' at #101 'walker' child 0 from a script, which it does not hold",
                "enter Rest::PushActions(#101 'walker', #101 'walker', 0) [load 1]",
                "push #101 'walker' action 1 wait 2.000 s newlist queue [1]",
                "return Rest::PushActions",
                "push #101 'walker' action 2 delete owner append queue [1 2]",
                "push #104 'box' action 3 wait 1.000 s newlist queue [3]",
                // The crate's slot stays taken until the callback is kept, so the box took another.
                "error mod:Scripts/Game/Command/rules.script:44:24: a GameObject handle (slot 3, generation 0) no longer names an object",
                "error   in Failing::PushActions at mod:Scripts/Game/Command/rules.script:44:24",
                "error   in (host) at mod:Scripts/Game/Command/rules.script:37:7",
            });
    REQUIRE_FALSE(world.registry.valid(crate));
    REQUIRE(queue(session, "walker") == std::vector<std::string>{"1 wait", "2 wait"});
    REQUIRE(queue(session, "box") == std::vector<std::string>{"3 wait"});
}

// Chosen: what the original does after an error in a command issued so was not observed.
TEST_CASE("A failure in a command a script issues fails the callback issuing it, and both keep what they did") {
    const Root root("openem4-game-issue-fail");
    root.write("Game/Command/rules.script", std::string(rules) + R"(
object Broken : CommandScript { void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 1.f); gKept->PushActionWait(ACTION_APPEND, 1.f); } };
object Lead : CommandScript
{
	Lead() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionWait(ACTION_NEWLIST, 3.f);
		Game::ExecuteCommand("Broken", Caller, Caller);
		Caller->PushActionWait(ACTION_APPEND, 2.f);
	}
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    const std::size_t before = session.world().trace.size();
    issue_now(session, "Lead", "walker", 0, 0);
    const std::vector<std::string> lines = lines_from(session.world(), before, false);
    REQUIRE(std::vector(lines.begin() + 2, lines.end()) == std::vector<std::string>{
                "push #101 'walker' action 1 wait 3.000 s newlist queue [1]",
                "issue Broken [load 1 mod:Scripts/Game/Command/rules.script from root 0] to #101 'walker' at #101 'walker' child 0 from a script, which it does not hold",
                "enter Broken::PushActions(#101 'walker', #101 'walker', 0) [load 1]",
                "push #101 'walker' action 2 wait 1.000 s newlist queue [2]",
                "remove #101 'walker' action 1 wait: never started",
                "error mod:Scripts/Game/Command/rules.script:34:166: the object is null in 'GameObject::PushActionWait'",
                "error   in Broken::PushActions at mod:Scripts/Game/Command/rules.script:34:166",
                "error   in (host) at mod:Scripts/Game/Command/rules.script:34:38",
                "error   in Lead::PushActions at mod:Scripts/Game/Command/rules.script:41:23",
                "error   in (host) at mod:Scripts/Game/Command/rules.script:38:7",
            });
    REQUIRE(queue(session, "walker") == std::vector<std::string>{"2 wait"});
    REQUIRE(session.failed());
    // The run goes on: the next command runs.
    issue_now(session, "Leave", "walker", 0, 0);
    REQUIRE(queue(session, "walker") == std::vector<std::string>{"3 wait", "4 wait", "5 wait"});
}

TEST_CASE("Scripts issue at most 1,024 commands and create at most 1,024 objects at one tick boundary") {
    const Root root("openem4-game-bounds");
    root.write("Game/Command/bounds.script", R"(
object Echo : CommandScript { void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::ExecuteCommand("Echo", Caller, Caller); } };
object Begin : CommandScript { Begin() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::ExecuteCommand("Echo", Caller, Caller); } };
object Idle : CommandScript { };
object Flood : CommandScript { Flood() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { int i; for (i = 0; i < 2000; i++) Game::CreateObject("mod:Prototypes/box.e4p", "box"); } };
object Volley : CommandScript { Volley() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { int i; for (i = 0; i < 1025; i++) Game::ExecuteCommand("Idle", Caller, Caller); } };
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    game::World& world = session.world();

    SECTION("a callback that issues past the bound fails, at each boundary anew") {
        for (const std::int64_t at : {0, 50}) {
            const std::size_t before = world.trace.size();
            session.issue("Volley", "walker", 0, 0, at);
            session.run_until(at);
            const std::vector<std::string> lines = lines_from(world, before, false);
            CHECK(count_lines(lines, "issue Idle") == 1024);
            CHECK(count_lines(lines, "error ") == 3);
            CHECK(lines[lines.size() - 3].ends_with(": more than 1024 commands issued by scripts at one tick boundary in 'Game::ExecuteCommand'"));
        }
    }
    // Each runs inside the one before, so the runtime's limit on nested script calls ends it.
    SECTION("a command that issues itself fails the callback that began it") {
        const std::size_t before = world.trace.size();
        issue_now(session, "Begin", "walker", 0, 0);
        const std::vector<std::string> lines = lines_from(world, before, false);
        CHECK(count_lines(lines, "enter Echo::PushActions") == 64);
        CHECK(count_lines(lines, "return Echo::PushActions") == 0);
        CHECK(count_lines(lines, ": script calls nest more than 64 deep") == 1);
        CHECK(session.failed());
    }
    SECTION("a callback that creates past the bound fails and keeps what it created") {
        const std::size_t before = world.trace.size();
        issue_now(session, "Flood", "walker", 0, 0);
        const std::vector<std::string> lines = lines_from(world, before, false);
        CHECK(count_lines(lines, "create #") == 1024);
        CHECK(lines[lines.size() - 3] == "error mod:Scripts/Game/Command/bounds.script:5:193: more than 1024 objects created by scripts at one tick boundary in 'Game::CreateObject'");
        CHECK(world.spawned.size() == 4 + 1024);
    }
}

TEST_CASE("An execute action whose target is deleted while it waits issues its command, which is dropped") {
    const Root root("openem4-game-rules-gone");
    root.write("Game/Command/rules.script", rules);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    session.issue("Fetch", "walker", "crate", 0);
    session.issue("Take", "van", "crate", 500);
    session.run_until(2150);
    const std::vector<std::string> lines = session.world().trace;
    REQUIRE(std::vector(lines.end() - 10, lines.end()) == std::vector<std::string>{
                "0.500 issue Take [load 1 mod:Scripts/Game/Command/rules.script from root 0] to #102 'van' at #103 'crate', which it does not hold",
                "0.500 enter Take::PushActions(#102 'van', #103 'crate', 0) [load 1]",
                "0.500 delete #103 'crate'",
                "0.500 return Take::PushActions",
                "1.050 finish #101 'walker' action 1 wait",
                "1.100 start #101 'walker' action 2 execute Take on #103 'crate' child 3 flag false",
                "1.100 issue Take to #101 'walker': its target #103 'crate' was deleted before the command ran",
                "1.100 finish #101 'walker' action 2 execute",
                "1.150 start #101 'walker' action 3 wait 1.000 s",
                "2.150 finish #101 'walker' action 3 wait",
            });
}

namespace {
content::E4mTrigger square(std::string name, float left, float bottom, float right, float top) {
    content::E4mTrigger made{};
    made.name = std::move(name);
    made.points = {{left, bottom, -782}, {right, bottom, -782}, {right, top, -782}, {left, top, -782}};
    made.closed = true;
    return made;
}

game::Trigger outline(std::vector<std::array<float, 2>> points) { return {.name = "test", .outline = std::move(points), .inside = {}}; }
}

TEST_CASE("A point on a trigger's left or lower edge is inside it, and one on its right or upper edge is not") {
    const game::Trigger box = outline({{100, -50}, {200, -50}, {200, 50}, {100, 50}});
    CHECK(game::inside(box, {150, 0, 0}));
    CHECK(game::inside(box, {100, 0, 0}));
    CHECK(game::inside(box, {150, -50, 0}));
    CHECK(game::inside(box, {100, -50, 0}));
    CHECK_FALSE(game::inside(box, {200, 0, 0}));
    CHECK_FALSE(game::inside(box, {150, 50, 0}));
    CHECK_FALSE(game::inside(box, {200, 50, 0}));
    CHECK_FALSE(game::inside(box, {std::nextafter(100.0f, 0.0f), 0, 0}));
    CHECK(game::inside(box, {std::nextafter(200.0f, 0.0f), 0, 0}));
    // Height is not looked at, nor the order of the points.
    CHECK(game::inside(box, {150, 0, 5000}));
    CHECK(game::inside(outline({{100, 50}, {200, 50}, {200, -50}, {100, -50}}), {100, 0, 0}));
    // A notch cut into the top of a square, and a slanted edge.
    const game::Trigger notched = outline({{0, 0}, {30, 0}, {30, 30}, {20, 30}, {15, 10}, {10, 30}, {0, 30}});
    CHECK(game::inside(notched, {5, 25, 0}));
    CHECK_FALSE(game::inside(notched, {15, 25, 0}));
    CHECK(game::inside(notched, {15, 5, 0}));
    // (12.5, 20) lies on the notch's slanted edge, which bounds the square's left part on its
    // right.
    CHECK_FALSE(game::inside(notched, {12.5f, 20, 0}));
    CHECK(game::inside(notched, {std::nextafter(12.5f, 0.0f), 20, 0}));
    CHECK_FALSE(game::inside(outline({}), {0, 0, 0}));
}

TEST_CASE("Triggers report the persons and vehicles inside them to the mission on every tick, before actions advance and timers fire") {
    const Root root("openem4-game-triggers");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Mission/watch.script", R"(
float gTriggerX;
float gTimerX;
object Watch : MissionScript
{
	int mCalls;
	Watch() { mCalls = 0; }
	void Start() { Mission::StartSingleTimer("Late", 1.5f); }
	void OnTrigger(const char *trigger, Actor *collider)
	{
		mCalls++;
		if (trigger == "gate") { Vector at = collider->GetPosition(); gTriggerX = at.x; }
	}
	void OnTimer(const char *timer, float time) { GameObjectList walkers("walker"); Vector at = walkers.GetObject(0)->GetPosition(); gTimerX = at.x; }
};
)");
    content::E4mMap map = yard();
    // The walker walks through the gate along y = 0; the van stands in the lot; the crate, an
    // object, lies in the gate's path but objects do not enter.
    map.triggers = {square("gate", 100, -50, 200, 50), square("lot", 400, 400, 600, 600)};
    map.objects[2].position = {150, 0, -782};
    game::Session session({root.path}, map, "yard");
    game::World& world = session.world();
    REQUIRE(lines_from(world, 5, false) == std::vector<std::string>{"trigger 'gate': 4 points, kinds 0, 0 inside", "trigger 'lot': 4 points, kinds 0, 1 inside"});
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/watch.script");
    const std::size_t before = world.trace.size();
    issue_now(session, "Walk", "walker", 300, 0);
    session.issue("Walk", "van", 1000, 500, 1000);
    session.run_until(1500);
    // In the tick of 1.5 s OnTrigger read the walker at x = 140, where the tick before left it;
    // then it walked, and the timer of that tick read it at 145.
    const std::string midway = session.capture();
    CHECK(midway.find("  gTriggerX = float 430c0000\n") != std::string::npos);
    CHECK(midway.find("  gTimerX = float 43110000\n") != std::string::npos);
    session.run_until(3050);
    const std::vector<std::string> lines = lines_from(world, before);
    REQUIRE(std::vector(lines.begin() + 6, lines.end()) == std::vector<std::string>{
                // The van stands in the lot from the start and is reported from the first tick.
                // Of a stay's calls the trace keeps the first, the others tracing the same.
                "0.050 enter Watch::OnTrigger('lot', #102 'van') [load 2]",
                "0.050 return Watch::OnTrigger",
                "0.050 start #101 'walker' action 1 move from (0.00, 0.00, -782.00) to (300.00, 0.00, -782.00)",
                "1.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #102 'van' at floor (1000.00, 500.00, -782.00)",
                "1.000 enter Walk::CheckTarget(#102 'van', floor (1000.00, 500.00, -782.00), 0) [load 1]",
                "1.000 return Walk::CheckTarget = true",
                "1.000 enter Walk::PushActions(#102 'van', floor (1000.00, 500.00, -782.00), 0) [load 1]",
                "1.000 push #102 'van' action 2 move to (1000.00, 500.00, -782.00) flag true newlist queue [2]",
                "1.000 return Walk::PushActions",
                "1.050 start #102 'van' action 2 move from (500.00, 500.00, -782.00) to (1000.00, 500.00, -782.00)",
                // At 1 s the walker reached x = 100, the gate's left edge: inside, and reported
                // in the next tick.
                "1.100 trigger 'gate': #101 'walker' entered",
                "1.100 enter Watch::OnTrigger('gate', #101 'walker') [load 2]",
                "1.100 return Watch::OnTrigger",
                "1.500 timer fire 'Late'",
                "1.500 enter Watch::OnTimer('Late', 1.500) [load 2]",
                "1.500 return Watch::OnTimer",
                // The van, slow to start, reached x = 600, the lot's right edge, at 1.75 s. Leaving
                // calls nothing.
                "1.800 trigger 'lot': #102 'van' left",
                // At 2 s the walker reached x = 200, the gate's right edge: outside.
                "2.100 trigger 'gate': #101 'walker' left",
                "2.800 finish #102 'van' action 2 move at (1000.00, 500.00, -782.00)",
                "3.050 finish #101 'walker' action 1 move at (300.00, 0.00, -782.00)",
            });
    // Start, OnTimer and OnTrigger are all called, so the mission has no callback this world leaves out.
    CHECK(count_lines(world.trace, "not called by this world") == 0);
    const std::string capture = session.capture();
    CHECK(capture.find("trigger 0 'gate' inside\ntrigger 1 'lot' inside\n") != std::string::npos);
    // One call for each tick inside: 35 for the van, from 0.05 to 1.75 s, and 20 for the walker,
    // from 1.05 to 2 s, the last where it stood at 1.95 s, at x = 195. None after either left.
    CHECK(capture.find("  Watch = {int 55; base mission 0}\n") != std::string::npos);
    CHECK(capture.find("  gTriggerX = float 43430000\n") != std::string::npos);
}

namespace {
// Ways to drive a session to a time: ticks back to back, frames at 60 a second, frames at 144 a
// second at game speed 2, and irregular frames with stalls. Each stops if the world is unloaded
// on the way.
struct Drive {
    std::string name;
    std::function<void(game::Session&, std::int64_t)> to;
};

std::vector<Drive> drives() {
    using std::chrono::nanoseconds;
    const auto steady = [](nanoseconds interval, int speed) {
        return [=](game::Session& session, std::int64_t until) {
            session.set_speed(speed);
            const std::uint64_t generation = session.generation();
            while (session.world().now_ms < until && session.generation() == generation) session.frame(interval, until);
        };
    };
    const auto irregular = [](game::Session& session, std::int64_t until) {
        std::uint64_t seed = 11;
        const std::uint64_t generation = session.generation();
        for (int frame = 1; session.world().now_ms < until && session.generation() == generation; ++frame) {
            session.frame(frame % 40 == 0 ? nanoseconds(1'500'000'000) : nanoseconds(100'000 + mix(seed) % 120'000'000), until);
        }
    };
    return {
        {"ticks back to back", [](game::Session& session, std::int64_t until) { session.run_until(until); }},
        {"60 frames a second", steady(nanoseconds(16'666'667), 1)},
        {"144 frames a second at speed 2", steady(nanoseconds(6'944'444), 2)},
        {"irregular frames", irregular},
    };
}

using Play = std::function<std::vector<std::string>(jobs::Scheduler*, const Drive&)>;

// Plays a scenario serially with ticks back to back, then with 0, 1, 2 and the machine's
// hardware threads of workers under every drive, and checks that each run gives the same
// record. play returns what the scenario observed: its trace and captures.
std::vector<std::string> everywhere(const Play& play) {
    const std::vector<Drive> ways = drives();
    const std::vector<std::string> reference = play(nullptr, ways[0]);
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{2}, cores}) {
        jobs::Scheduler scheduler(workers);
        for (const Drive& drive : ways) {
            INFO(workers << " workers, " << drive.name);
            CHECK(play(&scheduler, drive) == reference);
        }
    }
    return reference;
}

struct Placed {
    std::uint32_t id;
    const char* name;
    float x, y;
};

// yard's ground and crate, with persons that hold Walk in place of the walker and the van.
content::E4mMap field(std::initializer_list<Placed> persons) {
    content::E4mMap map = yard();
    map.objects.erase(map.objects.begin(), map.objects.begin() + 2);
    for (const Placed& person : persons) {
        content::E4mObject object{};
        object.type = 16;
        object.id = person.id;
        object.name = person.name;
        object.prototype = "mod:Prototypes/person.e4p";
        object.position = {person.x, person.y, -782};
        object.commands = {"Walk"};
        map.objects.push_back(std::move(object));
    }
    return map;
}

// The trace from the first line holding " issue ", without lines naming a temporary path.
std::vector<std::string> from_first_issue(const std::vector<std::string>& trace) {
    std::vector<std::string> lines;
    for (const std::string& line : trace) {
        if (lines.empty() && line.find(" issue ") == std::string::npos) continue;
        if (line.find(" gives no commands: ") == std::string::npos) lines.push_back(line);
    }
    return lines;
}

// Moves to the crate's place in these maps, then has the target taken.
constexpr std::string_view grab = R"(
object Grab : CommandScript
{
	Grab() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Vector(300, 100, -782), true);
		Caller->PushActionExecuteCommand(ACTION_APPEND, "Take", Target, 0, false);
	}
};
)";

// Three timers due together; the second's callback stops a timer named Leave, which a test's hook
// takes as the script asking for an unload. The destructor stops the third.
constexpr std::string_view leaver = R"(
object Leaver : MissionScript
{
	int mFired;
	Leaver() { mFired = 0; }
	~Leaver() { Mission::StopTimer("Third"); }
	void Start() { Mission::StartSingleTimer("First", 1.f); Mission::StartSingleTimer("Second", 1.f); Mission::StartSingleTimer("Third", 1.f); }
	void OnTimer(const char *timer, float time) { mFired++; if (timer == "Second") Mission::StopTimer("Leave"); }
};
)";

// Waits, then walks east from the tick of 1 s.
constexpr std::string_view hold = R"(
object Hold : CommandScript
{
	Hold() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 0.9f); Caller->PushActionMove(ACTION_APPEND, Vector(500, 0, -782), true); }
};
)";

// What scripts load into a session's world for the unload tests, and the orders: u1 and u2 wait
// and then walk, so that their routes are asked for at 1 s; Walk orders stand for 1 s and
// 2 s, and the mission's three timers are due at 1 s.
void prepare_leave(game::Session& session) {
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/leaver.script");
    session.issue("Hold", "u1", 0, 0, 0);
    session.issue("Hold", "u2", 0, 0, 0);
    session.issue("Walk", "u3", 300, 200, 1000);
    session.issue("Walk", "u1", 300, 0, 1000);
    session.issue("Walk", "u2", 300, 100, 2000);
}

const content::E4mMap& leave_map() {
    static const content::E4mMap map = field({{301, "u1", 0, 0}, {302, "u2", 0, 100}, {303, "u3", 0, 200}});
    return map;
}

// The next world: yard, a walk and the mission's timers, to 6 s.
std::vector<std::string> play_yard(game::Session& session, const Drive& drive) {
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/leaver.script");
    session.issue("Walk", "walker", 300, 400, 0);
    session.issue("Errand", "van", 0, 0, 1000);
    drive.to(session, 6000);
    std::vector<std::string> out = session.world().trace;
    out.push_back(session.capture());
    return out;
}
}

// The script's own host call, or the harness during a command's callback, asks for an unload at
// 1 s while routes are asked for, timers are due and commands wait for 1 s and 2 s. The callback
// runs to its end, the world unloads, nothing more of the tick runs, and the next world plays as
// a fresh session plays it.
TEST_CASE("An unload asked for during a callback happens when the callback returns, and the next world plays as a fresh session does") {
    const Root root("openem4-game-leave");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", std::string(rules) + std::string(hold));
    root.write("Game/Mission/leaver.script", leaver);
    std::vector<std::string> fresh;
    {
        game::Session session({root.path}, yard(), "yard");
        fresh = play_yard(session, drives()[0]);
    }
    const auto play = [&](bool by_script) {
        return [&, by_script](jobs::Scheduler* scheduler, const Drive& drive) {
            game::Session session({root.path}, leave_map(), "field", scheduler);
            int moves = 0;
            session.on_host_call([&](std::string_view signature, const script::HostCall& call) {
                if (by_script && signature == "void Mission::StopTimer(const char*)" && call.text(0) == "Leave") session.unload_world();
                if (!by_script && signature == "void GameObject::PushActionMove(int, Vector, bool)" && session.world().now_ms == 1000 && ++moves == 1) session.unload_world();
            });
            prepare_leave(session);
            const std::uint64_t generation = session.generation();
            drive.to(session, 3000);
            std::vector<std::string> out = from_first_issue(session.world().trace);
            out.push_back("now " + std::to_string(session.world().now_ms) + ", generation " + std::to_string(session.generation() - generation));
            session.on_host_call({});
            session.load_world({root.path}, yard(), "yard");
            CHECK(play_yard(session, drive) == fresh);
            return out;
        };
    };

    SECTION("asked for by the script's own host call while timers fire") {
        const std::vector<std::string> record = everywhere(play(true));
        const std::vector<std::string> tail(record.end() - 19, record.end());
        CHECK(tail == std::vector<std::string>{
                  "0.950 finish #301 'u1' action 1 wait",
                  "0.950 finish #302 'u2' action 3 wait",
                  "1.000 start #301 'u1' action 2 move from (0.00, 0.00, -782.00) to (500.00, 0.00, -782.00)",
                  "1.000 start #302 'u2' action 4 move from (0.00, 100.00, -782.00) to (500.00, 0.00, -782.00)",
                  "1.000 timer fire 'First'",
                  "1.000 enter Leaver::OnTimer('First', 1.000) [load 3]",
                  "1.000 return Leaver::OnTimer",
                  "1.000 timer fire 'Second'",
                  "1.000 enter Leaver::OnTimer('Second', 1.000) [load 3]",
                  "1.000 unload asked for",
                  "1.000 timer stop 'Leave': none running",
                  "1.000 return Leaver::OnTimer",
                  // The third timer, due now, and the commands for 1 s and 2 s never run.
                  "1.000 unload 3 mod:Scripts/Game/Mission/leaver.script",
                  "1.000 timer stop 'Third'",
                  "1.000 unload 2 mod:Scripts/Game/Command/rules.script",
                  "1.000 unload 1 mod:Scripts/Game/Command/orders.script",
                  "1.000 discard route for #301 'u1' action 2: the world is unloading",
                  "1.000 discard route for #302 'u2' action 4: the world is unloading",
                  "now 0, generation 1",
              });
    }
    SECTION("asked for by the harness while a command's callback runs") {
        const std::vector<std::string> record = everywhere(play(false));
        const std::vector<std::string> tail(record.end() - 14, record.end());
        CHECK(tail == std::vector<std::string>{
                  "1.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #303 'u3' at floor (300.00, 200.00, -782.00)",
                  "1.000 enter Walk::CheckTarget(#303 'u3', floor (300.00, 200.00, -782.00), 0) [load 1]",
                  "1.000 return Walk::CheckTarget = true",
                  "1.000 enter Walk::PushActions(#303 'u3', floor (300.00, 200.00, -782.00), 0) [load 1]",
                  "1.000 unload asked for",
                  "1.000 push #303 'u3' action 5 move to (300.00, 200.00, -782.00) flag true newlist queue [5]",
                  "1.000 return Walk::PushActions",
                  // The move it pushed never starts; u1's order for 1 s never runs.
                  "1.000 unload 3 mod:Scripts/Game/Mission/leaver.script",
                  "1.000 timer stop 'Third': none running",
                  "1.000 unload 2 mod:Scripts/Game/Command/rules.script",
                  "1.000 unload 1 mod:Scripts/Game/Command/orders.script",
                  "1.000 discard route for #301 'u1' action 2: the world is unloading",
                  "1.000 discard route for #302 'u2' action 4: the world is unloading",
                  "now 0, generation 1",
              });
    }
}

TEST_CASE("Loading and playing a world that unloads during a callback 20 times leaves the heap level") {
    const Root root("openem4-game-leave-heap");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", std::string(rules) + std::string(hold));
    root.write("Game/Mission/leaver.script", leaver);
    game::Session session({root.path}, leave_map(), "field");
    session.on_host_call([&](std::string_view signature, const script::HostCall& call) {
        if (signature == "void Mission::StopTimer(const char*)" && call.text(0) == "Leave") session.unload_world();
    });
    std::vector<std::ptrdiff_t> heap;
    heap.reserve(20);
    for (int i = 0; i < 20; ++i) {
        prepare_leave(session);
        // The unload at 1 s ends the run there.
        session.run_until(3000);
        REQUIRE(session.world().spawned.empty());
        heap.push_back(heap_in_use);
        session.load_world({root.path}, leave_map(), "field");
    }
    CHECK(heap == std::vector<std::ptrdiff_t>(heap.size(), heap.front()));
}

// Three units ordered at one tick to take one crate: the two that reach it in the same tick take
// it in spawn order and the second finds it gone, as does the third later. A player's command and
// a command a trigger's callback issues reach one unit at one tick: the script's runs inside the
// callback, the player's after it. A unit deleted at a tick is not the target or caller of a
// command at that tick.
TEST_CASE("Units ordered at one tick onto one target, a player's and a script's command for one unit at one tick, and a unit deleted in the tick it is ordered") {
    const Root root("openem4-game-targeting");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", std::string(rules) + std::string(grab));
    root.write("Game/Mission/watch.script", R"(
object Watch : MissionScript
{
	Watch() {}
	void OnTrigger(const char *trigger, Actor *collider) { Game::ExecuteCommand("Rest", (GameObject*)collider, collider); Game::DeactivateTrigger("halt"); }
};
)");
    content::E4mMap map = field({{201, "p1", 0, 0}, {202, "p2", -100, 100}, {203, "p3", 0, 200}, {204, "p4", 1000, 0}, {205, "p5", 0, -300}});
    map.objects[0].position = {300, 100, -782};
    map.triggers = {square("halt", 600, -50, 700, 50)};
    const std::vector<std::string> record = everywhere([&](jobs::Scheduler* scheduler, const Drive& drive) {
        game::Session session({root.path}, map, "field", scheduler);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/watch.script");
        session.issue("Leave", "p5", 0, 0, 0);
        session.issue("Grab", "p1", "crate", 1100);
        session.issue("Grab", "p2", "crate", 1100);
        session.issue("Grab", "p3", "crate", 1100);
        session.issue("KeepTarget", "p1", "p5", 1100);
        session.issue("Walk", "p5", 0, -500, 1100);
        session.issue("Walk", "p4", 500, 0, 1100);
        session.issue("Walk", "p4", 1000, 0, 4250);
        drive.to(session, 7400);
        std::vector<std::string> out = from_first_issue(session.world().trace);
        out.push_back(session.capture());
        return out;
    });
    const std::string rules_load = " [load 2 mod:Scripts/Game/Command/rules.script from root 0] to ";
    const std::string walk_load = " [load 1 mod:Scripts/Game/Command/orders.script from root 0] to ";
    REQUIRE(std::vector(record.begin(), record.end() - 1) == std::vector<std::string>{
                "0.000 issue Leave" + rules_load + "#205 'p5' at floor (0.00, 0.00, -782.00), which it does not hold",
                "0.000 enter Leave::PushActions(#205 'p5', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "0.000 push #205 'p5' action 1 wait 1.000 s newlist queue [1]",
                "0.000 push #205 'p5' action 2 delete owner append queue [1 2]",
                "0.000 push #205 'p5' action 3 wait 1.000 s append queue [1 2 3]",
                "0.000 return Leave::PushActions",
                "0.050 start #205 'p5' action 1 wait 1.000 s",
                // p5 goes as actions advance, before the commands of 1.1 s run.
                "1.050 finish #205 'p5' action 1 wait",
                "1.100 start #205 'p5' action 2 delete owner",
                "1.100 delete #205 'p5'",
                "1.100 remove #205 'p5' action 3 wait: never started",
                "1.100 issue Grab" + rules_load + "#201 'p1' at #103 'crate', which it does not hold",
                "1.100 enter Grab::PushActions(#201 'p1', #103 'crate', 0) [load 2]",
                "1.100 push #201 'p1' action 4 move to (300.00, 100.00, -782.00) flag true newlist queue [4]",
                "1.100 push #201 'p1' action 5 execute Take on #103 'crate' child 0 flag false append queue [4 5]",
                "1.100 return Grab::PushActions",
                "1.100 issue Grab" + rules_load + "#202 'p2' at #103 'crate', which it does not hold",
                "1.100 enter Grab::PushActions(#202 'p2', #103 'crate', 0) [load 2]",
                "1.100 push #202 'p2' action 6 move to (300.00, 100.00, -782.00) flag true newlist queue [6]",
                "1.100 push #202 'p2' action 7 execute Take on #103 'crate' child 0 flag false append queue [6 7]",
                "1.100 return Grab::PushActions",
                "1.100 issue Grab" + rules_load + "#203 'p3' at #103 'crate', which it does not hold",
                "1.100 enter Grab::PushActions(#203 'p3', #103 'crate', 0) [load 2]",
                "1.100 push #203 'p3' action 8 move to (300.00, 100.00, -782.00) flag true newlist queue [8]",
                "1.100 push #203 'p3' action 9 execute Take on #103 'crate' child 0 flag false append queue [8 9]",
                "1.100 return Grab::PushActions",
                "1.100 issue KeepTarget to #201 'p1': its target #205 'p5' was deleted before the command ran",
                "1.100 issue Walk to #205 'p5': deleted before the command ran",
                "1.100 issue Walk" + walk_load + "#204 'p4' at floor (500.00, 0.00, -782.00)",
                "1.100 enter Walk::CheckTarget(#204 'p4', floor (500.00, 0.00, -782.00), 0) [load 1]",
                "1.100 return Walk::CheckTarget = true",
                "1.100 enter Walk::PushActions(#204 'p4', floor (500.00, 0.00, -782.00), 0) [load 1]",
                "1.100 push #204 'p4' action 10 move to (500.00, 0.00, -782.00) flag true newlist queue [10]",
                "1.100 return Walk::PushActions",
                "1.150 start #201 'p1' action 4 move from (0.00, 0.00, -782.00) to (300.00, 100.00, -782.00)",
                "1.150 start #202 'p2' action 6 move from (-100.00, 100.00, -782.00) to (300.00, 100.00, -782.00)",
                "1.150 start #203 'p3' action 8 move from (0.00, 200.00, -782.00) to (300.00, 100.00, -782.00)",
                "1.150 start #204 'p4' action 10 move from (1000.00, 0.00, -782.00) to (500.00, 0.00, -782.00)",
                // At 4 s p4 stands at x = 700, the trigger's right edge, outside; at 4.05 s inside,
                // which the next tick's check finds.
                "4.250 trigger 'halt': #204 'p4' entered",
                "4.250 enter Watch::OnTrigger('halt', #204 'p4') [load 3]",
                // The script's command runs inside the trigger's callback. The callback then
                // switches the trigger off, or it would run again on each tick p4 rests inside.
                "4.250 issue Rest" + rules_load + "#204 'p4' at #204 'p4' child 0 from a script, which it does not hold",
                "4.250 enter Rest::PushActions(#204 'p4', #204 'p4', 0) [load 2]",
                "4.250 push #204 'p4' action 11 wait 2.000 s newlist queue [11]",
                "4.250 remove #204 'p4' action 10 move: aborted at (695.00, 0.00, -782.00)",
                "4.250 return Rest::PushActions",
                "4.250 deactivate trigger 'halt': 1 of that name",
                "4.250 return Watch::OnTrigger",
                "4.250 start #204 'p4' action 11 wait 2.000 s",
                // The player's command, waiting since setup, runs in the commands' turn, after it.
                "4.250 issue Walk" + walk_load + "#204 'p4' at floor (1000.00, 0.00, -782.00)",
                "4.250 enter Walk::CheckTarget(#204 'p4', floor (1000.00, 0.00, -782.00), 0) [load 1]",
                "4.250 return Walk::CheckTarget = true",
                "4.250 enter Walk::PushActions(#204 'p4', floor (1000.00, 0.00, -782.00), 0) [load 1]",
                "4.250 push #204 'p4' action 12 move to (1000.00, 0.00, -782.00) flag true newlist queue [12]",
                "4.250 remove #204 'p4' action 11 wait: aborted with 2.000 s left",
                "4.250 return Walk::PushActions",
                "4.300 start #204 'p4' action 12 move from (695.00, 0.00, -782.00) to (1000.00, 0.00, -782.00)",
                // p1 and p3 walk 316.23 units and arrive together; p1 comes first in spawn order,
                // and its command runs inside its action, before p3's action starts.
                "4.350 finish #201 'p1' action 4 move at (300.00, 100.00, -782.00)",
                "4.350 finish #203 'p3' action 8 move at (300.00, 100.00, -782.00)",
                "4.400 trigger 'halt': #204 'p4' left",
                "4.400 start #201 'p1' action 5 execute Take on #103 'crate' child 0 flag false",
                "4.400 issue Take" + rules_load + "#201 'p1' at #103 'crate' child 0 from a script, which it does not hold",
                "4.400 enter Take::PushActions(#201 'p1', #103 'crate', 0) [load 2]",
                "4.400 delete #103 'crate'",
                "4.400 return Take::PushActions",
                "4.400 finish #201 'p1' action 5 execute",
                "4.400 start #203 'p3' action 9 execute Take on #103 'crate' child 0 flag false",
                "4.400 issue Take to #203 'p3': its target #103 'crate' was deleted before the command ran",
                "4.400 finish #203 'p3' action 9 execute",
                "5.150 finish #202 'p2' action 6 move at (300.00, 100.00, -782.00)",
                "5.200 start #202 'p2' action 7 execute Take on #103 'crate' child 0 flag false",
                "5.200 issue Take to #202 'p2': its target #103 'crate' was deleted before the command ran",
                "5.200 finish #202 'p2' action 7 execute",
                "7.350 finish #204 'p4' action 12 move at (1000.00, 0.00, -782.00)",
            });
    // p4 walked out of the trigger again on the player's order.
    CHECK(record.back().find("trigger 0 'halt' off inside\n") != std::string::npos);
}

// At 1.05 s: a trigger's callback deletes the person who entered; another's deletes a person later
// in the same pass, whose entry is then never reported; a timer due in that tick uses the handle
// to it; a command deletes its own caller and another then creates an object in the freed slot;
// a command deletes its caller and then uses it, and is undone; a command deletes the caller of a
// command after it in the same pass. No handle to a deleted object succeeds afterwards, and the
// trigger's callback failing at one on every tick of a stay is traced once.
TEST_CASE("Callbacks delete their own object, the object that triggered them and objects later in the same pass") {
    const Root root("openem4-game-deletion");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", std::string(rules) + R"(
object VanishThenWait : CommandScript { VanishThenWait() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::RemoveGameObject(Caller); Caller->PushActionWait(ACTION_APPEND, 1.f); } };
)");
    root.write("Game/Mission/watch.script", R"(
GameObject *gMarked;
object Watch : MissionScript
{
	Watch() {}
	void Start() { Mission::StartSingleTimer("Check", 1.1f); }
	void OnTrigger(const char *trigger, Actor *collider)
	{
		if (trigger == "mark") gMarked = (GameObject*)collider;
		if (trigger == "pit") Game::RemoveGameObject((GameObject*)collider);
		if (trigger == "cull") Game::RemoveGameObject(gMarked);
	}
	void OnTimer(const char *timer, float time) { gMarked->PushActionWait(ACTION_APPEND, 1.f); }
};
)");
    content::E4mMap map = field({{401, "a", 0, 0}, {402, "b", 0, 500}, {403, "c", 0, 600}, {404, "d", 0, 1000}, {405, "e", 0, 1500}, {406, "f", 0, 2000}, {407, "g", 100, 2000}});
    map.triggers = {square("pit", 100, -50, 200, 50), square("mark", 50, 450, 60, 650), square("cull", 100, 450, 200, 650)};
    std::vector<game::Entity> slots;
    const std::vector<std::string> record = everywhere([&](jobs::Scheduler* scheduler, const Drive& drive) {
        game::Session session({root.path}, map, "field", scheduler);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/watch.script");
        session.issue("Walk", "a", 300, 0, 0);
        session.issue("Walk", "b", 300, 500, 0);
        session.issue("Walk", "c", 300, 600, 0);
        session.issue("Keep", "d", 0, 0, 0);
        session.issue("Vanish", "d", 0, 0, 1100);
        session.issue("Make", "b", 0, 0, 1100);
        session.issue("Use", "b", 0, 0, 1100);
        session.issue("VanishThenWait", "e", 0, 0, 1100);
        session.issue("Take", "f", "g", 1100);
        session.issue("Walk", "g", 300, 2000, 1100);
        const game::Entity d = session.find_object("d");
        drive.to(session, 1100);
        slots = {d, session.find_object("box")};
        drive.to(session, 4000);
        std::vector<std::string> out = from_first_issue(session.world().trace);
        out.push_back(session.capture());
        return out;
    });
    // The box took d's slot under the next version.
    CHECK(entt::to_entity(slots[1]) == entt::to_entity(slots[0]));
    CHECK(entt::to_version(slots[1]) == entt::to_version(slots[0]) + 1);
    const std::string rules_load = " [load 2 mod:Scripts/Game/Command/rules.script from root 0] to ";
    const std::vector<std::string> lines(record.begin() + 24, record.end() - 1);
    REQUIRE(lines == std::vector<std::string>{
                // b and c reach mark's left edge at 0.55 s and its right edge at 0.65 s; each is
                // found in the next tick.
                "0.600 trigger 'mark': #402 'b' entered",
                "0.600 enter Watch::OnTrigger('mark', #402 'b') [load 3]",
                "0.600 return Watch::OnTrigger",
                "0.600 trigger 'mark': #403 'c' entered",
                "0.600 enter Watch::OnTrigger('mark', #403 'c') [load 3]",
                "0.600 return Watch::OnTrigger",
                "0.700 trigger 'mark': #402 'b' left",
                "0.700 trigger 'mark': #403 'c' left",
                "1.100 trigger 'pit': #401 'a' entered",
                "1.100 enter Watch::OnTrigger('pit', #401 'a') [load 3]",
                "1.100 delete #401 'a'",
                "1.100 remove #401 'a' action 1 move: aborted at (100.00, 0.00, -782.00)",
                "1.100 return Watch::OnTrigger",
                // b's callback deletes c, which the pass then skips: c's entry is not reported.
                "1.100 trigger 'cull': #402 'b' entered",
                // b walks on through cull, whose callback runs on each tick and now fails at the
                // handle to c: 19 times until b leaves, traced the first time.
                "1.100 enter Watch::OnTrigger('cull', #402 'b') [load 3]",
                "1.100 delete #403 'c'",
                "1.100 remove #403 'c' action 3 move: aborted at (100.00, 600.00, -782.00)",
                "1.100 return Watch::OnTrigger",
                // The timer due in the same tick holds the handle to c.
                "1.100 timer fire 'Check'",
                "1.100 enter Watch::OnTimer('Check', 1.100) [load 3]",
                "1.100 error mod:Scripts/Game/Mission/watch.script:13:71: a Person handle (slot 4, generation 0) no longer names an object",
                "1.100 error   in Watch::OnTimer at mod:Scripts/Game/Mission/watch.script:13:71",
                "1.100 error   in (host) at mod:Scripts/Game/Mission/watch.script:13:7",
                "1.100 issue Vanish" + rules_load + "#404 'd' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.100 enter Vanish::PushActions(#404 'd', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "1.100 delete #404 'd'",
                "1.100 return Vanish::PushActions",
                "1.100 issue Make" + rules_load + "#402 'b' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.100 enter Make::PushActions(#402 'b', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "1.100 create #408 'box' from mod:Prototypes/box.e4p at (-65500.00, 65500.00, -65500.00)",
                "1.100 return Make::PushActions",
                // The kept handle to d does not name the box in its slot.
                "1.100 issue Use" + rules_load + "#402 'b' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.100 enter Use::PushActions(#402 'b', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "1.100 error mod:Scripts/Game/Command/rules.script:6:158: a Person handle (slot 5, generation 0) no longer names an object",
                "1.100 error   in Use::PushActions at mod:Scripts/Game/Command/rules.script:6:158",
                "1.100 error   in (host) at mod:Scripts/Game/Command/rules.script:6:75",
                // Deleted, its caller fails at once, and stays deleted.
                "1.100 issue VanishThenWait" + rules_load + "#405 'e' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.100 enter VanishThenWait::PushActions(#405 'e', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "1.100 delete #405 'e'",
                "1.100 error mod:Scripts/Game/Command/rules.script:34:213: a Person handle (slot 6, generation 0) no longer names an object",
                "1.100 error   in VanishThenWait::PushActions at mod:Scripts/Game/Command/rules.script:34:213",
                "1.100 error   in (host) at mod:Scripts/Game/Command/rules.script:34:97",
                "1.100 issue Take" + rules_load + "#406 'f' at #407 'g', which it does not hold",
                "1.100 enter Take::PushActions(#406 'f', #407 'g', 0) [load 2]",
                "1.100 delete #407 'g'",
                "1.100 return Take::PushActions",
                "1.100 issue Walk to #407 'g': deleted before the command ran",
                "1.150 enter Watch::OnTrigger('cull', #402 'b') [load 3]",
                "1.150 error mod:Scripts/Game/Mission/watch.script:11:48: a Person handle (slot 4, generation 0) no longer names an object",
                "1.150 error   in Watch::OnTrigger at mod:Scripts/Game/Mission/watch.script:11:48",
                "1.150 error   in (host) at mod:Scripts/Game/Mission/watch.script:7:7",
                "2.100 trigger 'cull': #402 'b' left",
                "3.050 finish #402 'b' action 2 move at (300.00, 500.00, -782.00)",
            });
    // a, c, d, e and g are gone; the box stands where it was created.
    const std::string& capture = record.back();
    CHECK(capture.find("'e' 'mod:") == std::string::npos);
    CHECK(capture.find("'a' 'mod:") == std::string::npos);
    CHECK(capture.find("'c' 'mod:") == std::string::npos);
    CHECK(capture.find("'d' 'mod:") == std::string::npos);
    CHECK(capture.find("'g' 'mod:") == std::string::npos);
    CHECK(capture.find("trigger 0 'pit' inside\ntrigger 1 'mark' inside\ntrigger 2 'cull' inside\n") != std::string::npos);
}

// Actions queued behind a running one when the owner is deleted, when their target is deleted,
// when a command replaces the queue and when the world unloads; a delete_owner pushed and removed
// in one callback; an object deleted while its route is asked for.
TEST_CASE("Pending actions go with their owner, their target, a replaced queue and an unloaded world") {
    const Root root("openem4-game-pending");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", std::string(rules) + R"(
object PushDrop : CommandScript { PushDrop() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionDeleteOwner(ACTION_APPEND); Caller->PushActionWait(ACTION_REPLACEFIRST, 1.f); } };
)");
    const content::E4mMap map = field({{501, "k", 0, 0}, {502, "l", 0, 100}, {503, "m", 0, 200}, {504, "n", 0, 300}, {505, "o", 0, 400}, {506, "q", 0, 500},
                                       {507, "h", 0, 600}, {508, "i", 0, 700}, {509, "j", 0, 800}});
    const std::vector<std::string> record = everywhere([&](jobs::Scheduler* scheduler, const Drive& drive) {
        game::Session session({root.path}, map, "field", scheduler);
        session.load_commands();
        session.issue("Errand", "k", 0, 0, 0);
        session.issue("Fetch", "m", "crate", 0);
        session.issue("PushDrop", "n", 0, 0, 0);
        session.issue("Take", "l", "crate", 500);
        session.issue("Take", "l", "k", 1000);
        session.issue("Walk", "h", 300, 600, 2000);
        session.issue("Walk", "i", 300, 700, 2000);
        session.issue("Errand", "o", 0, 0, 2000);
        session.issue("Take", "j", "h", 2050);
        session.issue("Newlist", "o", 0, 0, 2050);
        session.issue("Errand", "q", 0, 0, 2950);
        drive.to(session, 3000);
        std::vector<std::string> out{session.capture()};
        session.unload_world();
        const std::vector<std::string> lines = from_first_issue(session.world().trace);
        out.insert(out.end(), lines.begin(), lines.end());
        return out;
    });
    // At 3 s q walks with two waits queued behind its move.
    CHECK(record[0].find("'q' 'mod:Prototypes/person.e4p' at 00000000 43fa0000 c4438000 commands 'Walk'\n"
                         "  action 15 move to 447a0000 00000000 c4438000 flag false started 3000 from 00000000 43fa0000 c4438000\n"
                         "  action 16 wait 1000\n  action 17 wait 2000\n") != std::string::npos);
    // n's delete owner is pushed and removed in one callback; the crate m's execute names goes at
    // 0.5 s and the command it runs at 1 s is dropped; k goes with its three actions; h goes at
    // the tick its move starts, with its route; o's Errand is replaced in the tick it is pushed;
    // the unload at 3 s discards q's route and nothing more is traced of its queue.
    REQUIRE(std::vector(record.begin() + 1, record.end()) == std::vector<std::string>{
                "0.000 issue Errand [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #501 'k' at floor (0.00, 0.00, -782.00), which it does not hold",
                "0.000 enter Errand::PushActions(#501 'k', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "0.000 push #501 'k' action 1 move to (1000.00, 0.00, -782.00) flag false newlist queue [1]",
                "0.000 push #501 'k' action 2 wait 1.000 s append queue [1 2]",
                "0.000 push #501 'k' action 3 wait 2.000 s append queue [1 2 3]",
                "0.000 return Errand::PushActions",
                "0.000 issue Fetch [load 2 mod:Scripts/Game/Command/rules.script from root 0] to #503 'm' at #103 'crate', which it does not hold",
                "0.000 enter Fetch::PushActions(#503 'm', #103 'crate', 0) [load 2]",
                "0.000 push #503 'm' action 4 wait 1.000 s newlist queue [4]",
                "0.000 push #503 'm' action 5 execute Take on #103 'crate' child 3 flag false append queue [4 5]",
                "0.000 push #503 'm' action 6 wait 1.000 s append queue [4 5 6]",
                "0.000 return Fetch::PushActions",
                "0.000 issue PushDrop [load 2 mod:Scripts/Game/Command/rules.script from root 0] to #504 'n' at floor (0.00, 0.00, -782.00), which it does not hold",
                "0.000 enter PushDrop::PushActions(#504 'n', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "0.000 push #504 'n' action 7 delete owner append queue [7]",
                "0.000 push #504 'n' action 8 wait 1.000 s replacefirst queue [8]",
                "0.000 remove #504 'n' action 7 delete owner: never started",
                "0.000 return PushDrop::PushActions",
                "0.050 start #501 'k' action 1 move from (0.00, 0.00, -782.00) to (1000.00, 0.00, -782.00)",
                "0.050 start #503 'm' action 4 wait 1.000 s",
                "0.050 start #504 'n' action 8 wait 1.000 s",
                "0.500 issue Take [load 2 mod:Scripts/Game/Command/rules.script from root 0] to #502 'l' at #103 'crate', which it does not hold",
                "0.500 enter Take::PushActions(#502 'l', #103 'crate', 0) [load 2]",
                "0.500 delete #103 'crate'",
                "0.500 return Take::PushActions",
                "1.000 issue Take [load 2 mod:Scripts/Game/Command/rules.script from root 0] to #502 'l' at #501 'k', which it does not hold",
                "1.000 enter Take::PushActions(#502 'l', #501 'k', 0) [load 2]",
                "1.000 delete #501 'k'",
                "1.000 remove #501 'k' action 1 move: aborted at (95.00, 0.00, -782.00)",
                "1.000 remove #501 'k' action 2 wait: never started",
                "1.000 remove #501 'k' action 3 wait: never started",
                "1.000 return Take::PushActions",
                "1.050 finish #503 'm' action 4 wait",
                "1.050 finish #504 'n' action 8 wait",
                "1.100 start #503 'm' action 5 execute Take on #103 'crate' child 3 flag false",
                "1.100 issue Take to #503 'm': its target #103 'crate' was deleted before the command ran",
                "1.100 finish #503 'm' action 5 execute",
                "1.150 start #503 'm' action 6 wait 1.000 s",
                "2.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #507 'h' at floor (300.00, 600.00, -782.00)",
                "2.000 enter Walk::CheckTarget(#507 'h', floor (300.00, 600.00, -782.00), 0) [load 1]",
                "2.000 return Walk::CheckTarget = true",
                "2.000 enter Walk::PushActions(#507 'h', floor (300.00, 600.00, -782.00), 0) [load 1]",
                "2.000 push #507 'h' action 9 move to (300.00, 600.00, -782.00) flag true newlist queue [9]",
                "2.000 return Walk::PushActions",
                "2.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #508 'i' at floor (300.00, 700.00, -782.00)",
                "2.000 enter Walk::CheckTarget(#508 'i', floor (300.00, 700.00, -782.00), 0) [load 1]",
                "2.000 return Walk::CheckTarget = true",
                "2.000 enter Walk::PushActions(#508 'i', floor (300.00, 700.00, -782.00), 0) [load 1]",
                "2.000 push #508 'i' action 10 move to (300.00, 700.00, -782.00) flag true newlist queue [10]",
                "2.000 return Walk::PushActions",
                "2.000 issue Errand [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #505 'o' at floor (0.00, 0.00, -782.00), which it does not hold",
                "2.000 enter Errand::PushActions(#505 'o', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "2.000 push #505 'o' action 11 move to (1000.00, 0.00, -782.00) flag false newlist queue [11]",
                "2.000 push #505 'o' action 12 wait 1.000 s append queue [11 12]",
                "2.000 push #505 'o' action 13 wait 2.000 s append queue [11 12 13]",
                "2.000 return Errand::PushActions",
                "2.050 start #505 'o' action 11 move from (0.00, 400.00, -782.00) to (1000.00, 0.00, -782.00)",
                "2.050 start #507 'h' action 9 move from (0.00, 600.00, -782.00) to (300.00, 600.00, -782.00)",
                "2.050 start #508 'i' action 10 move from (0.00, 700.00, -782.00) to (300.00, 700.00, -782.00)",
                "2.050 issue Take [load 2 mod:Scripts/Game/Command/rules.script from root 0] to #509 'j' at #507 'h', which it does not hold",
                "2.050 enter Take::PushActions(#509 'j', #507 'h', 0) [load 2]",
                "2.050 delete #507 'h'",
                "2.050 remove #507 'h' action 9 move: aborted at (0.00, 600.00, -782.00)",
                "2.050 discard route for #507 'h' action 9: the object was deleted",
                "2.050 return Take::PushActions",
                "2.050 issue Newlist [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #505 'o' at floor (0.00, 0.00, -782.00), which it does not hold",
                "2.050 enter Newlist::PushActions(#505 'o', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "2.050 push #505 'o' action 14 wait 5.000 s newlist queue [14]",
                "2.050 remove #505 'o' action 11 move: aborted at (0.00, 400.00, -782.00)",
                "2.050 remove #505 'o' action 12 wait: never started",
                "2.050 remove #505 'o' action 13 wait: never started",
                "2.050 return Newlist::PushActions",
                "2.100 discard route for #508 'i' action 10: the topology changed since it was asked for; asking again",
                "2.100 start #505 'o' action 14 wait 5.000 s",
                "2.150 finish #503 'm' action 6 wait",
                "2.950 issue Errand [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #506 'q' at floor (0.00, 0.00, -782.00), which it does not hold",
                "2.950 enter Errand::PushActions(#506 'q', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "2.950 push #506 'q' action 15 move to (1000.00, 0.00, -782.00) flag false newlist queue [15]",
                "2.950 push #506 'q' action 16 wait 1.000 s append queue [15 16]",
                "2.950 push #506 'q' action 17 wait 2.000 s append queue [15 16 17]",
                "2.950 return Errand::PushActions",
                "3.000 start #506 'q' action 15 move from (0.00, 500.00, -782.00) to (1000.00, 0.00, -782.00)",
                "3.000 unload 2 mod:Scripts/Game/Command/rules.script",
                "3.000 unload 1 mod:Scripts/Game/Command/orders.script",
                "3.000 discard route for #506 'q' action 15: the world is unloading",
            });
}

// Each insertion mode pushed at the tick a move starts, while its route is still asked for.
TEST_CASE("The five insertion modes against a running move whose route is still asked for") {
    const Root root("openem4-game-modes-route");
    root.write("Game/Command/orders.script", orders);
    const content::E4mMap map = field({{601, "r1", 0, 0}, {602, "r2", 0, 100}, {603, "r3", 0, 200}, {604, "r4", 0, 300}, {605, "r5", 0, 400}});
    const std::vector<std::string> record = everywhere([&](jobs::Scheduler* scheduler, const Drive& drive) {
        game::Session session({root.path}, map, "field", scheduler);
        session.load_commands();
        const char* modes[]{"Newlist", "Append", "Insert", "AfterFirst", "ReplaceFirst"};
        for (int unit = 0; unit < 5; ++unit) {
            const std::string name = "r" + std::to_string(unit + 1);
            session.issue("Walk", name, 500, 100.0f * static_cast<float>(unit), 950);
            session.issue(modes[unit], name, 0, 0, 1000);
        }
        drive.to(session, 12000);
        std::vector<std::string> out = from_first_issue(session.world().trace);
        out.push_back(session.capture());
        return out;
    });
    REQUIRE(std::vector(record.begin(), record.end() - 1) == std::vector<std::string>{
                "0.950 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #601 'r1' at floor (500.00, 0.00, -782.00)",
                "0.950 enter Walk::CheckTarget(#601 'r1', floor (500.00, 0.00, -782.00), 0) [load 1]",
                "0.950 return Walk::CheckTarget = true",
                "0.950 enter Walk::PushActions(#601 'r1', floor (500.00, 0.00, -782.00), 0) [load 1]",
                "0.950 push #601 'r1' action 1 move to (500.00, 0.00, -782.00) flag true newlist queue [1]",
                "0.950 return Walk::PushActions",
                "0.950 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #602 'r2' at floor (500.00, 100.00, -782.00)",
                "0.950 enter Walk::CheckTarget(#602 'r2', floor (500.00, 100.00, -782.00), 0) [load 1]",
                "0.950 return Walk::CheckTarget = true",
                "0.950 enter Walk::PushActions(#602 'r2', floor (500.00, 100.00, -782.00), 0) [load 1]",
                "0.950 push #602 'r2' action 2 move to (500.00, 100.00, -782.00) flag true newlist queue [2]",
                "0.950 return Walk::PushActions",
                "0.950 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #603 'r3' at floor (500.00, 200.00, -782.00)",
                "0.950 enter Walk::CheckTarget(#603 'r3', floor (500.00, 200.00, -782.00), 0) [load 1]",
                "0.950 return Walk::CheckTarget = true",
                "0.950 enter Walk::PushActions(#603 'r3', floor (500.00, 200.00, -782.00), 0) [load 1]",
                "0.950 push #603 'r3' action 3 move to (500.00, 200.00, -782.00) flag true newlist queue [3]",
                "0.950 return Walk::PushActions",
                "0.950 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #604 'r4' at floor (500.00, 300.00, -782.00)",
                "0.950 enter Walk::CheckTarget(#604 'r4', floor (500.00, 300.00, -782.00), 0) [load 1]",
                "0.950 return Walk::CheckTarget = true",
                "0.950 enter Walk::PushActions(#604 'r4', floor (500.00, 300.00, -782.00), 0) [load 1]",
                "0.950 push #604 'r4' action 4 move to (500.00, 300.00, -782.00) flag true newlist queue [4]",
                "0.950 return Walk::PushActions",
                "0.950 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #605 'r5' at floor (500.00, 400.00, -782.00)",
                "0.950 enter Walk::CheckTarget(#605 'r5', floor (500.00, 400.00, -782.00), 0) [load 1]",
                "0.950 return Walk::CheckTarget = true",
                "0.950 enter Walk::PushActions(#605 'r5', floor (500.00, 400.00, -782.00), 0) [load 1]",
                "0.950 push #605 'r5' action 5 move to (500.00, 400.00, -782.00) flag true newlist queue [5]",
                "0.950 return Walk::PushActions",
                "1.000 start #601 'r1' action 1 move from (0.00, 0.00, -782.00) to (500.00, 0.00, -782.00)",
                "1.000 start #602 'r2' action 2 move from (0.00, 100.00, -782.00) to (500.00, 100.00, -782.00)",
                "1.000 start #603 'r3' action 3 move from (0.00, 200.00, -782.00) to (500.00, 200.00, -782.00)",
                "1.000 start #604 'r4' action 4 move from (0.00, 300.00, -782.00) to (500.00, 300.00, -782.00)",
                "1.000 start #605 'r5' action 5 move from (0.00, 400.00, -782.00) to (500.00, 400.00, -782.00)",
                "1.000 issue Newlist [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #601 'r1' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.000 enter Newlist::PushActions(#601 'r1', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.000 push #601 'r1' action 6 wait 5.000 s newlist queue [6]",
                "1.000 remove #601 'r1' action 1 move: aborted at (0.00, 0.00, -782.00)",
                "1.000 return Newlist::PushActions",
                "1.000 issue Append [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #602 'r2' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.000 enter Append::PushActions(#602 'r2', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.000 push #602 'r2' action 7 wait 5.000 s append queue [*2 7]",
                "1.000 return Append::PushActions",
                "1.000 issue Insert [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #603 'r3' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.000 enter Insert::PushActions(#603 'r3', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.000 push #603 'r3' action 8 wait 5.000 s insert queue [8 3]",
                "1.000 suspend #603 'r3' action 3 at (0.00, 200.00, -782.00)",
                "1.000 return Insert::PushActions",
                "1.000 issue AfterFirst [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #604 'r4' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.000 enter AfterFirst::PushActions(#604 'r4', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.000 push #604 'r4' action 9 wait 5.000 s insertafterfirst queue [*4 9]",
                "1.000 return AfterFirst::PushActions",
                "1.000 issue ReplaceFirst [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #605 'r5' at floor (0.00, 0.00, -782.00), which it does not hold",
                "1.000 enter ReplaceFirst::PushActions(#605 'r5', floor (0.00, 0.00, -782.00), 0) [load 1]",
                "1.000 push #605 'r5' action 10 wait 5.000 s replacefirst queue [10]",
                "1.000 finish #605 'r5' action 5 move at (0.00, 400.00, -782.00): replaced",
                "1.000 return ReplaceFirst::PushActions",
                "1.050 start #601 'r1' action 6 wait 5.000 s",
                "1.050 start #603 'r3' action 8 wait 5.000 s",
                "6.000 finish #602 'r2' action 2 move at (500.00, 100.00, -782.00)",
                "6.000 finish #604 'r4' action 4 move at (500.00, 300.00, -782.00)",
                "6.050 finish #601 'r1' action 6 wait",
                "6.050 finish #603 'r3' action 8 wait",
                "6.050 finish #605 'r5' action 10 wait",
                "6.050 start #602 'r2' action 7 wait 5.000 s",
                "6.050 start #604 'r4' action 9 wait 5.000 s",
                "6.100 start #603 'r3' action 3 move from (0.00, 200.00, -782.00) to (500.00, 200.00, -782.00)",
                "11.050 finish #602 'r2' action 7 wait",
                "11.050 finish #604 'r4' action 9 wait",
                "11.100 finish #603 'r3' action 3 move at (500.00, 200.00, -782.00)",
            });
}

namespace {
// Holds the route job of a move to y = held until opened.
struct HeldRoute {
    float held;
    std::mutex mutex;
    std::condition_variable changed;
    bool holding = false, open = false;

    game::Route route(const game::RouteQuery& query) {
        if (query.to[1] == held) {
            std::unique_lock lock(mutex);
            holding = true;
            changed.notify_all();
            changed.wait(lock, [&] { return open; });
            holding = false;
        }
        return game::straight_route(query);
    }
    void until_holding() {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return holding; });
    }
    bool still_holding() {
        const std::lock_guard lock(mutex);
        return holding;
    }
    void release() {
        {
            const std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }
};
}

TEST_CASE("The tick boundary after an object with a route job running is deleted does not wait for that job") {
    const Root root("openem4-game-held-route");
    root.write("Game/Command/orders.script", orders);
    root.write("Game/Command/rules.script", rules);
    HeldRoute gate{.held = 600};
    // Room for one queued job: asking for i's route waits until a worker has taken h's, so h's is
    // running, not still queued and cancelled, when Take deletes h in the same tick.
    jobs::Scheduler scheduler(2, 1);
    game::Session session({root.path}, field({{507, "h", 0, 600}, {508, "i", 0, 700}, {509, "j", 0, 800}}), "field", &scheduler);
    session.world().router = [&](const game::RouteQuery& query) { return gate.route(query); };
    session.load_commands();
    session.issue("Walk", "h", 300, 600, 1000);
    session.issue("Walk", "i", 300, 700, 1000);
    session.issue("Take", "j", "h", 1050);
    session.run_until(1050);
    gate.until_holding();
    session.run_until(1100);
    CHECK(gate.still_holding());
    CHECK(position(session, "i") == game::Vec3{5, 700, -782});
    gate.release();
    const std::vector<std::string>& trace = session.world().trace;
    CHECK(std::ranges::count(trace, std::string("1.050 discard route for #507 'h' action 1: the object was deleted")) == 1);
    CHECK(std::ranges::count(trace, std::string("1.100 discard route for #508 'i' action 2: the topology changed since it was asked for; asking again")) == 1);
}

namespace {
std::string float_bits(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(std::bit_cast<std::uint32_t>(value)));
    return text;
}
}

TEST_CASE("Captures compare floats within the position tolerance and every other byte exactly") {
    const auto capture = [](float x, int time, const char* flag, float script) {
        return "time " + std::to_string(time) + " step 50 speeds 42c80000 43c80000\nentity 1 person #101 'walker one' 'mod:Prototypes/walker.e4p' at " + float_bits(x) +
               " 00000000 c4438000 commands 'Walk'\n  action 1 move to 447a0000 00000000 c4438000 flag " + flag +
               " started 0 from 00000000 00000000 c4438000\n  Pulse = {int 10, float " + float_bits(script) + "; base mission 0}\n";
    };
    const std::string reference = capture(100, 1000, "false", 1);
    CHECK(game::compare_captures(reference, reference).empty());
    CHECK(game::compare_captures(reference, capture(std::nextafter(100.0f, 200.0f), 1000, "false", 1)).empty());
    CHECK(game::compare_captures(reference, capture(100.009f, 1000, "false", 1.009f)).empty());
    const std::string apart = game::compare_captures(reference, capture(100.011f, 1000, "false", 1));
    CHECK(apart.starts_with("line 2: 'entity 1 person #101 'walker one'"));
    CHECK(apart.ends_with(": 100.000 and 100.011 differ by more than 0.010"));
    CHECK(game::compare_captures(reference, capture(100, 1050, "false", 1)).starts_with("line 1: "));
    CHECK(game::compare_captures(reference, capture(100, 1000, "true", 1)).starts_with("line 3: "));
    CHECK(game::compare_captures(reference, capture(100, 1000, "false", 1.02f)).starts_with("line 4: "));
    CHECK(game::compare_captures(reference, reference + "timer 1 'Late' due 1020 period 1020 single\n").starts_with("line 5: '' against 'timer 1"));
}

namespace {
// One person's move, alone in a world with one trigger, ticked until it arrives: the ticks of its
// first entry into the trigger and of its arrival, and whether a tick left it exactly on the
// outline or arriving exactly as the tick ended.
struct Passage {
    std::int64_t entry = -1, arrival = -1;
    bool on_outline = false, exact_arrival = false;
};

// Whether a point lies exactly on an edge of the outline, by the arithmetic game::inside uses.
bool on_outline(const game::Trigger& trigger, game::Vec3 point) {
    const std::vector<std::array<float, 2>>& outline = trigger.outline;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const std::array<float, 2>& p = outline[j];
        const std::array<float, 2>& q = outline[i];
        if (p[1] == point[1] && q[1] == point[1] && std::min(p[0], q[0]) <= point[0] && point[0] <= std::max(p[0], q[0])) return true;
        if ((p[1] > point[1]) == (q[1] > point[1])) continue;
        const std::array<float, 2>& lower = p[1] > point[1] ? q : p;
        const std::array<float, 2>& upper = p[1] > point[1] ? p : q;
        const double across = (static_cast<double>(upper[0]) - lower[0]) * (static_cast<double>(point[1]) - lower[1]);
        const double along = (static_cast<double>(upper[1]) - lower[1]) * (static_cast<double>(point[0]) - lower[0]);
        if (across == along) return true;
    }
    return false;
}

Passage pass(jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 start, game::Vec3 target, float speed, std::int64_t step) {
    game::World world;
    world.jobs = &serial;
    world.step_ms = step;
    world.person_speed = speed;
    world.triggers = {trigger};
    const game::Entity unit = game::spawn(world, {.kind = game::Kind::person, .map_id = 1, .name = "unit"}, start, {});
    game::push(world, unit, game::Insert::newlist, game::Action{.type = game::Action::Type::move, .target = target});
    game::advance(world);
    const double length = game::straight_route({start, target}).length;
    Passage passage;
    for (std::int64_t tick = 1; passage.arrival < 0; ++tick) {
        world.now_ms += step;
        game::apply_routes(world);
        game::advance(world);
        game::check_triggers(world, [&](const std::string&, game::Entity) { passage.entry = passage.entry < 0 ? tick : passage.entry; });
        passage.on_outline = passage.on_outline || on_outline(world.triggers[0], world.registry.get<game::Position>(unit).value);
        if (world.registry.all_of<game::Actions>(unit)) continue;
        passage.arrival = tick;
        // As advance computes it.
        passage.exact_arrival = static_cast<double>(speed) * static_cast<double>(world.now_ms) / 1000 == length;
    }
    return passage;
}
}

// Measures how far a start position, the speed or the step can change before the tick of a
// trigger entry or of an arrival changes, on random slanted moves and on authored-style moves
// with whole-unit coordinates along an axis. Prints a table; T07 in plan/TASKS.md records it.
// Run it with: openem4_tests "[calibration]"
TEST_CASE("Calibration of position tolerance against trigger entries and arrivals", "[.calibration]") {
    constexpr int moves = 1000;
    std::uint64_t seed = 2026;
    const auto uniform = [&](double low, double high) {
        const double part = (high - low) * (static_cast<double>(mix(seed) >> 11) / 9007199254740992.0);
        return low + part;
    };
    struct Family {
        const char* name;
        game::Trigger trigger;
        std::vector<std::pair<game::Vec3, game::Vec3>> moves;
    };
    Family slanted{"random slanted", outline({{1000, -400}, {1600, -300}, {1500, 500}, {950, 350}}), {}};
    Family authored{"whole units along x", outline({{1000, -500}, {1500, -500}, {1500, 500}, {1000, 500}}), {}};
    for (int i = 0; i < moves; ++i) {
        slanted.moves.push_back({{static_cast<float>(uniform(600, 800)), static_cast<float>(uniform(-200, 200)), 0},
                                 {static_cast<float>(uniform(1700, 1900)), static_cast<float>(uniform(-200, 200)), 0}});
        const auto x = static_cast<float>(500 + mix(seed) % 401), y = static_cast<float>(static_cast<int>(mix(seed) % 801) - 400);
        authored.moves.push_back({{x, y, 0}, {x + static_cast<float>(800 + mix(seed) % 701), y, 0}});
    }

    // A change to a move: start pushed along the path, the speed, or the step.
    struct Change {
        std::string name;
        std::function<Passage(jobs::Scheduler&, const game::Trigger&, game::Vec3, game::Vec3)> run;
    };
    // Each change runs ahead along the path and back.
    std::vector<Change> changes;
    for (const float sign : {1.0f, -1.0f}) {
        changes.push_back({sign > 0 ? "start +1 ulp in x" : "start -1 ulp in x", [sign](jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 from, game::Vec3 to) {
                               from[0] = std::nextafter(from[0], sign > 0 ? to[0] : -to[0]);
                               return pass(serial, trigger, from, to, 100, 50);
                           }});
        for (const double size : {1e-4, 1e-3, 1e-2, 0.05, 0.1, 0.5, 1.0, 2.5}) {
            const double shift = sign * size;
            char name[48];
            std::snprintf(name, sizeof name, "start %+g units", shift);
            changes.push_back({name, [shift](jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 from, game::Vec3 to) {
                                   const game::Route line = game::straight_route({from, to});
                                   for (std::size_t k = 0; k < 3; ++k) {
                                       const double moved = shift * (line.offset[k] / line.length);
                                       from[k] = static_cast<float>(from[k] + moved);
                                   }
                                   return pass(serial, trigger, from, to, 100, 50);
                               }});
        }
        changes.push_back({sign > 0 ? "speed +1 ulp" : "speed -1 ulp", [sign](jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 from, game::Vec3 to) {
                               return pass(serial, trigger, from, to, std::nextafter(100.0f, sign > 0 ? 200.0f : 0.0f), 50);
                           }});
        for (const double size : {1e-6, 1e-5, 1e-4, 1e-3, 1e-2}) {
            const double relative = sign * size;
            char name[48];
            std::snprintf(name, sizeof name, "speed x(1 %+g)", relative);
            changes.push_back({name, [relative](jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 from, game::Vec3 to) {
                                   return pass(serial, trigger, from, to, static_cast<float>(100 * (1 + relative)), 50);
                               }});
        }
    }
    for (const std::int64_t step : {49, 51}) {
        changes.push_back({"step " + std::to_string(step) + " ms", [step](jobs::Scheduler& serial, const game::Trigger& trigger, game::Vec3 from, game::Vec3 to) {
                               return pass(serial, trigger, from, to, 100, step);
                           }});
    }

    jobs::Scheduler serial(0);
    for (const Family& family : {slanted, authored}) {
        std::vector<Passage> base;
        std::size_t on_outline_count = 0, exact = 0;
        for (const auto& [from, to] : family.moves) {
            base.push_back(pass(serial, family.trigger, from, to, 100, 50));
            on_outline_count += base.back().on_outline;
            exact += base.back().exact_arrival;
            REQUIRE(base.back().entry > 0);
        }
        std::printf("calibration %s: %d moves, %zu with a tick on the outline, %zu arriving exactly as a tick ends\n", family.name, moves, on_outline_count, exact);
        for (const Change& change : changes) {
            std::size_t entries = 0, arrivals = 0;
            std::int64_t largest = 0;
            for (std::size_t i = 0; i < family.moves.size(); ++i) {
                const Passage changed = change.run(serial, family.trigger, family.moves[i].first, family.moves[i].second);
                // A different step is compared in time, not ticks.
                const std::int64_t step = change.name.starts_with("step") ? std::stoll(change.name.substr(5)) : 50;
                const auto at = [&](std::int64_t tick, std::int64_t length) { return (tick * length + 49) / 50; };
                const std::int64_t entry = at(changed.entry, step), arrival = at(changed.arrival, step);
                entries += entry != base[i].entry;
                arrivals += arrival != base[i].arrival;
                largest = std::max({largest, std::abs(entry - base[i].entry), std::abs(arrival - base[i].arrival)});
            }
            std::printf("calibration %s, %s: entry tick changed in %zu, arrival tick in %zu, by at most %lld\n", family.name, change.name.c_str(), entries, arrivals,
                        static_cast<long long>(largest));
        }
    }
}

namespace {
// Terrain rules written for these tests: open ground, a gate and a road block closed to vehicles,
// a red light that holds only traffic, and rough ground closed to cars and at half speed for
// trucks; for persons, a fence closed to civilians and not to squad members, grass that halves a
// civilian's speed, and a locked door closed to both.
constexpr std::string_view test_terrains = R"(<terrains>
<terrain name="Freely accessible"><car value="1.0"/><truck value="1.0"/><traffic value="1.0"/></terrain>
<terrain name="Barricade"><car value="0.0"/><truck value="0.0"/><traffic value="0.0"/></terrain>
<terrain name="Road Block"><car value="0.0"/><truck value="0.0"/><traffic value="0.0"/></terrain>
<terrain name="TLRed"><car value="1.0"/><truck value="1.0"/><traffic value="0.0"/></terrain>
<terrain name="Rough"><car value="0.0"/><truck value="0.5"/></terrain>
<terrain name="Fence"><civilian value="0.0"/><squad value="1.0"/></terrain>
<terrain name="Grass"><civilian value="0.5"/><squad value="1.0"/></terrain>
<terrain name="Locked"><civilian value="0.0"/><squad value="0.0"/></terrain>
</terrains>
)";

// Commands written for these tests: open every virtual object named Gate, open the gate and fail,
// make the caller an offroad vehicle, and turn the light green.
constexpr std::string_view navigation_orders = R"(
object OpenGate : CommandScript
{
	OpenGate() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList gates = Game::GetActors("gate");
		for (int i = 0; i < gates.GetNumActors(); i++) gates.GetActor(i)->SetVirtualObjectTerrain("freely accessible");
	}
};
object OpenGateBadly : CommandScript
{
	OpenGateBadly() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList gates = Game::GetActors("Gate");
		gates.GetActor(0)->SetVirtualObjectTerrain("Freely accessible");
		gates.GetActor(1)->SetVirtualObjectTerrain("Freely accessible");
	}
};
object Offroad : CommandScript
{
	Offroad() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetTerrain(TERRAIN_OFFROAD); }
};
object Green : CommandScript
{
	Green() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList lights = Game::GetActors("Light");
		lights.GetActor(0)->SetVirtualObjectTerrain("Freely accessible");
	}
};
)";

// A file under a root, outside its Scripts directory.
void put(const Root& root, std::string_view name, std::string_view bytes) {
    const std::filesystem::path file = root.path / name;
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// A prototype file holding only a TerrainClass, as tests/content.cpp writes one.
std::string prototype_file(std::string_view logical, std::uint32_t terrain_class) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    text(logical);
    u32(1);
    u32(1);
    text("Prototype");
    u32(0);
    u32(1);
    text("TerrainClass");
    u32(1);
    u32(terrain_class);
    return out;
}

// A prototype file whose physics object holds one box, width along x, height along y and length
// along z, standing on the object's origin, with its router collision set, and a TerrainClass.
std::string wall_file(std::string_view logical, float width, float height, float length, std::int32_t terrain_class = 0) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    const auto open = [&](std::string_view name, std::uint32_t children) {
        u32(1);
        text(name);
        u32(children);
    };
    const auto integer = [&](std::string_view name, std::int32_t value) {
        text(name);
        u32(1);
        u32(static_cast<std::uint32_t>(value));
    };
    const auto real = [&](std::string_view name, float value) {
        text(name);
        u32(2);
        u32(std::bit_cast<std::uint32_t>(value));
    };
    text(logical);
    u32(1);
    open("Prototype", 2);
    open("PhysicsObject", 1);
    open("RigidBody", 1);
    open("Geom", 0);
    u32(10);
    integer("class", 1);
    for (const char* name : {"x", "y", "z", "Yaw", "Pitch", "Roll"}) real(name, 0);
    real("width", width);
    real("height", height);
    real("length", length);
    u32(12);
    for (const char* name : {"x", "y", "z"}) real(name, 0);
    for (int i = 0; i < 9; ++i) real("R" + std::to_string(i), i % 4 == 0 ? 1.0f : 0.0f);
    u32(3);
    real("modelTransX", 0);
    real("modelTransY", 0);
    real("modelTransZ", length / 2);
    open("RouterCollisions", 1);
    open("Collision", 0);
    u32(3);
    integer("body", 0);
    integer("geom", 0);
    integer("collision", 1);
    u32(0);
    u32(1);
    integer("TerrainClass", terrain_class);
    return out;
}

content::E4mStreet street(std::vector<std::array<float, 2>> points, float offset = 100, float z = -782) {
    content::E4mStreet made{};
    for (const auto& point : points) made.points.push_back({point[0], point[1], z});
    made.lane_offsets.assign(points.size() - 1, offset);
    return made;
}

content::E4mVirtualObject area(std::string name, std::string terrain, float x0, float y0, float x1, float y1) {
    content::E4mVirtualObject made{};
    made.name = std::move(name);
    made.terrain = std::move(terrain);
    made.height = 512;
    made.points = {{x0, y0, -782}, {x1, y0, -782}, {x1, y1, -782}, {x0, y1, -782}};
    made.closed = true;
    return made;
}

content::E4mObject placed(std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position, std::string path = {}) {
    content::E4mObject object{};
    object.type = type;
    object.id = id;
    object.name = std::move(name);
    object.prototype = "mod:Prototypes/" + object.name + ".e4p";
    object.position = position;
    object.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    object.commands = {"Walk", "OpenGate", "OpenGateBadly", "Offroad", "Green"};
    object.path = std::move(path);
    return object;
}

// Streets on mission 01's flat ground, each lane 100 units right of its centre line: south (y 0)
// and north (y 1000) from x -2000 to 2000; west (x -1500) and east (x 1500) between them, whose
// ends lie on both; a middle street (x 0) from y -1000 to 2000 crossing both; and a dead end south
// from (3200, 0) to (3200, -3200). A car (class 1) and a truck (class 2) stand on the south street's
// eastbound lane near its west end.
content::E4mMap ladder() {
    content::E4mMap map = yard();
    map.objects = {placed(8, 301, "car", {-7600, -100, -782}), placed(8, 302, "truck", {-7600, -100, -782})};
    map.streets = {street({{-8000, 0}, {8000, 0}}),     street({{-8000, 4000}, {8000, 4000}}), street({{-6000, 0}, {-6000, 4000}}),
                   street({{6000, 0}, {6000, 4000}}),   street({{0, -4000}, {0, 8000}}),       street({{3200, 0}, {3200, -3200}})};
    return map;
}

// A root with the orders, the terrain rules and the car's and truck's prototypes.
void prepare(const Root& root) {
    root.write("Game/Command/orders.script", std::string(orders) + std::string(navigation_orders));
    put(root, "Specs/terrain.xml", test_terrains);
    put(root, "Prototypes/car.e4p", prototype_file("mod:Prototypes/car.e4p", 1));
    put(root, "Prototypes/truck.e4p", prototype_file("mod:Prototypes/truck.e4p", 2));
}

// The points of the route an object's current move drives through over the streets.
std::vector<game::Vec3> via(game::Session& session, std::string_view name) {
    const auto* actions = session.world().registry.try_get<game::Actions>(session.find_object(name));
    if (!actions || !actions->queue.front().route) return {};
    return actions->queue.front().route->via;
}

std::vector<std::string> with_word(const std::vector<std::string>& lines, std::string_view word) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.find(word) != std::string::npos) kept.push_back(line);
    }
    return kept;
}
}

TEST_CASE("Streets join where an end lies on another street and where two cross at one height, and turn back only at dead ends") {
    const content::E4mMap map = ladder();
    const game::Network network = game::build_network(map.streets, false, {});
    // The south street is cut where the west, middle, dead-end and east streets meet it, the north
    // street at three, the middle street at two: 15 stretches, a lane each way.
    REQUIRE(network.lanes.size() == 30);
    const auto lane = [&](std::size_t index) { return std::pair{network.lanes[index].stretch.start, network.lanes[index].stretch.end}; };
    // Eastbound keeps to the south of the centre line, westbound to the north.
    REQUIRE(lane(0) == std::pair{game::Vec3{-8000, -100, -782}, game::Vec3{-6000, -100, -782}});
    REQUIRE(lane(1) == std::pair{game::Vec3{-6000, 100, -782}, game::Vec3{-8000, 100, -782}});
    // The west street northbound starts at its join with the south street, east of its centre.
    REQUIRE(lane(18) == std::pair{game::Vec3{-5900, 0, -782}, game::Vec3{-5900, 4000, -782}});
    const auto turns = [&](std::size_t index) {
        std::vector<std::uint32_t> to;
        for (std::uint32_t t = network.lanes[index].first_turn; t < network.lanes[index].first_turn + network.lanes[index].turns; ++t) to.push_back(network.turns[t].to);
        return to;
    };
    // At the T-junction the eastbound lane goes on east or turns north, never back.
    REQUIRE(turns(0) == std::vector<std::uint32_t>{2, 18});
    // At the crossing with the middle street: on east, south or north.
    REQUIRE(turns(2) == std::vector<std::uint32_t>{4, 23, 24});
    // The south street's west end and the dead end's end join nothing: a lane into each turns back.
    REQUIRE(turns(1) == std::vector<std::uint32_t>{0});
    REQUIRE(turns(28) == std::vector<std::uint32_t>{29});
    REQUIRE(network.lanes[28].stretch.end == game::Vec3{3100, -3200, -782});

    // An end 40 units from a street joins it and moves onto it; one 60 units away does not.
    const game::Network gaps = game::build_network({street({{0, 0}, {1000, 0}}), street({{500, 40}, {500, 500}}), street({{2000, 0}, {3000, 0}}), street({{2500, 60}, {2500, 500}})}, false, {});
    REQUIRE(gaps.lanes.size() == 10);
    REQUIRE(gaps.lanes[4].stretch.start == game::Vec3{600, 0, -782});
    REQUIRE(gaps.lanes[8].stretch.start == game::Vec3{2600, 60, -782});
    // Streets crossing 300 units apart in height pass over each other; at one height they join.
    REQUIRE(game::build_network({street({{0, 0}, {1000, 0}}), street({{500, -500}, {500, 500}}, 100, -482)}, false, {}).lanes.size() == 4);
    REQUIRE(game::build_network({street({{0, 0}, {1000, 0}}), street({{500, -500}, {500, 500}})}, false, {}).lanes.size() == 8);
    // Waterways and land streets make separate networks.
    content::E4mStreet waterway = street({{500, -500}, {500, 500}});
    waterway.water = true;
    REQUIRE(game::build_network({street({{0, 0}, {1000, 0}}), waterway}, false, {}).lanes.size() == 2);
    REQUIRE(game::build_network({street({{0, 0}, {1000, 0}}), waterway}, true, {}).lanes.size() == 2);
}

TEST_CASE("A vehicle drives the right-hand lane across a T-junction, through a four-way crossing and into a dead end") {
    const Root root("openem4-game-streets");
    prepare(root);
    game::Session session({root.path}, ladder(), "ladder");
    session.load_commands();
    game::World& world = session.world();
    REQUIRE(world.trace[5] == "0.000 navigation: 0 areas, 6 streets in 30 lanes, 0 waterways in 0 lanes, 0 paths");

    SECTION("left at a T-junction") {
        const std::size_t before = world.trace.size();
        issue_now(session, "Walk", "car", -5950, 2000);
        session.run_until(100);
        // Along the eastbound lane, across to the west street's northbound lane, up it and off
        // the street to the point.
        REQUIRE(via(session, "car") == std::vector<game::Vec3>{{-6000, -100, -782}, {-5900, 0, -782}, {-5900, 2000, -782}, {-5950, 2000, -782}});
        session.run_until(16000);
        REQUIRE(with_word(lines_from(world, before), "'car' action 1") == std::vector<std::string>{
                    "0.000 push #301 'car' action 1 move to (-5950.00, 2000.00, -782.00) flag true newlist queue [1]",
                    "0.050 start #301 'car' action 1 move from (-7600.00, -100.00, -782.00) to (-5950.00, 2000.00, -782.00)",
                    "0.100 route #301 'car' action 1 by street: 4 points, 3791.42 units",
                    // 20 units a tick once it has gathered speed.
                    "10.050 finish #301 'car' action 1 move at (-5950.00, 2000.00, -782.00)",
                });
    }
    SECTION("through a four-way crossing, straight on and turning") {
        session.world().registry.get<game::Position>(session.find_object("car")).value = {100, -3600, -782};
        issue_now(session, "Walk", "car", 100, 7600);
        session.run_until(100);
        REQUIRE(via(session, "car") == std::vector<game::Vec3>{{100, 0, -782}, {100, 4000, -782}, {100, 7600, -782}});
        session.world().registry.get<game::Position>(session.find_object("truck")).value = {-4000, -100, -782};
        issue_now(session, "Walk", "truck", 50, 2000);
        session.run_until(200);
        REQUIRE(via(session, "truck") == std::vector<game::Vec3>{{0, -100, -782}, {100, 0, -782}, {100, 2000, -782}, {50, 2000, -782}});
    }
    SECTION("east and back west, each on its own side") {
        issue_now(session, "Walk", "car", 7600, -100);
        session.run_until(20000);
        REQUIRE(position(session, "car")[1] == -100);
        session.run_until(42000);
        REQUIRE(position(session, "car") == game::Vec3{7600, -100, -782});
        issue_now(session, "Walk", "car", -7600, 100);
        session.run_until(42100);
        // Across to the westbound lane first, then west on it.
        REQUIRE(via(session, "car").front() == game::Vec3{7600, 100, -782});
        session.run_until(65000);
        REQUIRE(position(session, "car")[1] == 100);
    }
    SECTION("into a dead end and out") {
        issue_now(session, "Walk", "car", 3150, -2800);
        session.run_until(100);
        REQUIRE(via(session, "car") == std::vector<game::Vec3>{{-6000, -100, -782}, {0, -100, -782}, {3200, -100, -782}, {3100, 0, -782}, {3100, -2800, -782}, {3150, -2800, -782}});
        session.run_until(40000);
        REQUIRE(position(session, "car") == game::Vec3{3150, -2800, -782});
        // Out on the northbound lane, then west on the south street's westbound lane.
        issue_now(session, "Walk", "car", -7600, 100);
        session.run_until(40100);
        REQUIRE(via(session, "car")[0] == game::Vec3{3300, -2800, -782});
        REQUIRE(via(session, "car")[2] == game::Vec3{3200, 100, -782});
    }
    SECTION("to a street joined to no other, over the ground") {
        content::E4mMap map = ladder();
        map.streets.push_back(street({{5000, 5000}, {6000, 5000}}));
        game::Session island({root.path}, map, "island");
        island.load_commands();
        const std::size_t before = island.world().trace.size();
        issue_now(island, "Walk", "car", 5500, 4950);
        island.run_until(100);
        const std::vector<std::string> routes = with_word(lines_from(island.world(), before), " route ");
        REQUIRE(routes.size() == 1);
        REQUIRE(routes[0].find("0.100 route #301 'car' action 1 over the ground: ") == 0);
    }
}

TEST_CASE("Of routes that take equal time, every run takes the same one") {
    const Root root("openem4-game-equal");
    prepare(root);
    // A square block of streets on the centre line, with a street in from the west and one out to
    // the east: round the north side and round the south side are both 3,800 units.
    content::E4mMap map = ladder();
    map.streets = {street({{-500, 500}, {500, 500}}, 0),   street({{-500, -500}, {500, -500}}, 0), street({{-500, -500}, {-500, 500}}, 0),
                   street({{500, -500}, {500, 500}}, 0),   street({{-1500, 0}, {-500, 0}}, 0),     street({{500, 0}, {1500, 0}}, 0)};
    map.objects[0].position = {-1400, 0, -782};
    const auto run = [&](jobs::Scheduler* scheduler) {
        game::Session session({root.path}, map, "square", scheduler);
        session.load_commands();
        issue_now(session, "Walk", "car", 1400, 0);
        session.run_until(100);
        REQUIRE(with_word(session.world().trace, " route ") == std::vector<std::string>{"0.100 route #301 'car' action 1 by street: 5 points, 3800.00 units"});
        return via(session, "car");
    };
    const std::vector<game::Vec3> reference = run(nullptr);
    REQUIRE(reference.size() == 5);
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, std::size_t{16}}) {
        jobs::Scheduler scheduler(workers);
        for (int repeat = 0; repeat < 3; ++repeat) CHECK(run(&scheduler) == reference);
    }
}

// The third probe run's cars drove through a road block, closed before or after the order, and over
// ground that halves their GetSpeedFactor, without slowing.
TEST_CASE("A vehicle under orders drives through areas closed to its class or slow for it, at full speed") {
    const Root root("openem4-game-blocked");
    prepare(root);
    const auto drives = [&](std::string_view unit, std::vector<content::E4mVirtualObject> areas) {
        content::E4mMap map = ladder();
        map.virtual_objects = std::move(areas);
        game::Session session({root.path}, map, "blocked");
        session.load_commands();
        const std::size_t before = session.world().trace.size();
        issue_now(session, "Walk", unit, -2000, -100);
        session.run_until(20000);
        return lines_from(session.world(), before);
    };
    const std::vector<std::string> car = drives("car", {});
    REQUIRE(with_word(car, " by street: 2 points, 5600.00 units").size() == 1);
    REQUIRE(with_word(car, " finish #301 'car' action 1 move at (-2000.00, -100.00, -782.00)").size() == 1);
    CHECK(drives("car", {area("Block", "Road Block", -4800, -300, -3200, 300)}) == car);
    CHECK(drives("truck", {area("Rough", "Rough", -4800, -300, -3200, 300)}) == drives("truck", {}));
}

TEST_CASE("A gate a script opens while a route is asked for has it asked for again, and stays open when its callback then fails") {
    const Root root("openem4-game-gate");
    prepare(root);
    content::E4mMap map = ladder();
    // A barricade across the dead-end street just south of its junction.
    map.virtual_objects = {area("Gate", "Barricade", 2800, -600, 3600, -200)};
    game::Session session({root.path}, map, "gate");
    session.load_commands();
    game::World& world = session.world();
    const std::size_t before = world.trace.size();

    SECTION("opened in the tick the move asks for its route") {
        session.issue("Walk", "car", 3150, -2800);
        session.issue("OpenGate", "car", 0, 0, 50);
        session.run_until(100);
        REQUIRE(with_word(lines_from(world, before), "terrain ") == std::vector<std::string>{"0.050 terrain area 0 'Gate': 'Barricade' to 'Freely accessible'"});
        REQUIRE(with_word(lines_from(world, before), " route ") == std::vector<std::string>{
                    "0.100 discard route for #301 'car' action 1: the topology changed since it was asked for; asking again",
                    "0.100 route #301 'car' action 1 by street: 6 points, 13791.42 units",
                });
        session.run_until(40000);
        REQUIRE(position(session, "car") == game::Vec3{3150, -2800, -782});
        REQUIRE(session.capture().find("area 0 'Gate' terrain 'Freely accessible'\n") != std::string::npos);
        REQUIRE(session.executed().at("ActorList Game::GetActors(const char*)") == 1);
    }
    SECTION("a callback that opens it and then fails leaves it open") {
        issue_now(session, "OpenGateBadly", "car", 0, 0);
        REQUIRE(lines_from(world, before, false) == std::vector<std::string>{
                    "issue OpenGateBadly [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #301 'car' at floor (0.00, 0.00, -782.00)",
                    "enter OpenGateBadly::PushActions(#301 'car', floor (0.00, 0.00, -782.00), 0) [load 1]",
                    "terrain area 0 'Gate': 'Barricade' to 'Freely accessible'",
                    "error mod:Scripts/Game/Command/orders.script:46:17: actor 1 of a list of 1 in 'ActorList::GetActor'",
                    "error   in OpenGateBadly::PushActions at mod:Scripts/Game/Command/orders.script:46:17",
                    "error   in (host) at mod:Scripts/Game/Command/orders.script:42:7",
                });
        REQUIRE(session.capture().find("area 0 'Gate' terrain 'Freely accessible'\n") != std::string::npos);
    }
}

TEST_CASE("A vehicle's class is its prototype's until SetTerrain changes it") {
    const Root root("openem4-game-classes");
    prepare(root);
    game::Session session({root.path}, ladder(), "classes");
    session.load_commands();
    game::World& world = session.world();
    REQUIRE(session.capture().find("entity 1 vehicle #301 'car' 'mod:Prototypes/car.e4p' at c5ed8000 c2c80000 c4438000 class 1 facing 3f800000 00000000 commands") != std::string::npos);
    REQUIRE(session.capture().find("entity 2 vehicle #302 'truck' 'mod:Prototypes/truck.e4p' at c5ed8000 c2c80000 c4438000 class 2 facing 3f800000 00000000 commands") != std::string::npos);
    issue_now(session, "Offroad", "car", 0, 0);
    REQUIRE(with_word(world.trace, " class ") == std::vector<std::string>{"0.000 class #301 'car': 3"});
    REQUIRE(session.capture().find("'car' 'mod:Prototypes/car.e4p' at c5ed8000 c2c80000 c4438000 class 3 ") != std::string::npos);
}

TEST_CASE("Placed objects follow their paths: forward and backward to the open end, round a loop and back and forth") {
    const Root root("openem4-game-paths");
    root.write("Game/Command/orders.script", orders);
    content::E4mMap map = yard();
    const auto path = [](std::string name, content::PathMode mode, std::vector<std::array<float, 2>> points, float offset, float speed, bool deletes) {
        content::E4mPath made{};
        made.name = std::move(name);
        made.mode = mode;
        for (const auto& point : points) made.points.push_back({point[0], point[1], -782});
        made.closed = mode == content::PathMode::loop;
        made.lane_offsets.assign(made.closed ? points.size() : points.size() - 1, offset);
        made.speed = speed;
        made.delete_at_end = deletes;
        return made;
    };
    map.paths = {path("Walk East", content::PathMode::forward, {{0, -3000}, {300, -3000}}, 14, 2, true),
                 path("Drive West", content::PathMode::backward, {{1000, -3500}, {1600, -3500}}, 100, 8, true),
                 path("Stay", content::PathMode::forward, {{0, -4000}, {200, -4000}}, 14, 2, false),
                 path("Round", content::PathMode::loop, {{2000, -3000}, {2400, -3000}, {2400, -2600}, {2000, -2600}}, 14, 2, true),
                 path("Shuttle", content::PathMode::ping_pong, {{3000, -3000}, {3400, -3000}}, 100, 8, true)};
    map.objects = {placed(16, 401, "stroller", {0, -3000, -782}, "Walk East"), placed(8, 402, "leaver", {1550, -3400, -782}, "Drive West"),
                   placed(16, 403, "stayer", {0, -4000, -782}, "Stay"),          placed(16, 404, "looper", {2000, -3000, -782}, "Round"),
                   placed(8, 405, "shuttle", {3000, -3100, -782}, "Shuttle"),    placed(16, 406, "lost", {0, 0, -782}, "Nowhere")};
    game::Session session({root.path}, map, "paths");
    session.load_commands();
    game::World& world = session.world();
    REQUIRE(with_word(world.trace, "following paths") == std::vector<std::string>{"0.000 following paths: persons 3, vehicles 2; naming a path the map lacks 1"});
    const std::size_t before = world.trace.size();
    session.run_until(1000);
    REQUIRE(position(session, "shuttle") == game::Vec3{3400, -3100, -782});
    session.run_until(1500);
    // Turned back on the other side of the line.
    REQUIRE(position(session, "shuttle") == game::Vec3{3400, -2900, -782});
    REQUIRE(world.registry.get<game::PathFollow>(session.find_object("shuttle")).reverse);
    session.run_until(3000);
    REQUIRE(position(session, "shuttle") == game::Vec3{3000, -3100, -782});
    session.run_until(3500);
    REQUIRE(lines_from(world, before) == std::vector<std::string>{
                // 550 units at 8 x 50 units a second, to the first point.
                "1.400 path end #402 'leaver' 'Drive West'",
                "1.400 delete #402 'leaver'",
                "2.150 path end #403 'stayer' 'Stay': stops",
                // 300 units at 2 x 50.
                "3.150 path end #401 'stroller' 'Walk East'",
                "3.150 delete #401 'stroller'",
            });
    // On its lane's side of the line to the end.
    REQUIRE(position(session, "stayer") == game::Vec3{200, -4014, -782});
    REQUIRE_FALSE(world.registry.all_of<game::PathFollow>(session.find_object("stayer")));
    // Persons keep to the lane too, which turns where the lanes of two segments cross: a lap of
    // four sides of 428 units.
    std::array<float, 4> around{3000, -4000, 3000, -4000};
    while (world.now_ms < 21000) {
        session.run_until(world.now_ms + 50);
        const game::Vec3 at = position(session, "looper");
        around = {std::min(around[0], at[0]), std::max(around[1], at[0]), std::min(around[2], at[1]), std::max(around[3], at[1])};
    }
    REQUIRE(around == std::array<float, 4>{1986, 2414, -3014, -2586});
    REQUIRE(session.capture().find("  path 'Round' forward next ") != std::string::npos);

    SECTION("an order takes a follower off its path, and it makes for its next point once idle") {
        issue_now(session, "Walk", "looper", 2000, -2000);
        session.run_until(36000);
        REQUIRE(world.registry.all_of<game::PathFollow>(session.find_object("looper")));
        session.run_until(38000);
        REQUIRE(position(session, "looper")[1] < -2000);
    }
}

TEST_CASE("Traffic on a path waits at a red light until a script turns it green") {
    const Root root("openem4-game-light");
    prepare(root);
    content::E4mMap map = yard();
    content::E4mPath road{};
    road.name = "Light Road";
    road.mode = content::PathMode::forward;
    road.points = {{5000, -3000, -782}, {6000, -3000, -782}};
    road.lane_offsets = {100};
    road.speed = 8;
    map.paths = {road};
    map.virtual_objects = {area("Light", "TLRed", 5400, -3300, 5600, -2700)};
    map.objects.push_back(placed(8, 501, "commuter", {5000, -3100, -782}, "Light Road"));
    game::Session session({root.path}, map, "light");
    session.load_commands();
    session.run_until(2000);
    // It stops a tick short of the light, as traffic, though its prototype makes it no class.
    REQUIRE(position(session, "commuter") == game::Vec3{5380, -3100, -782});
    session.issue("Green", "walker", 0, 0);
    session.run_until(4000);
    const std::vector<std::string> lines = with_word(session.world().trace, "commuter");
    REQUIRE(lines.size() == 2);
    REQUIRE(lines[0].starts_with("0.000 prototype mod:Prototypes/commuter.e4p gives no terrain class: "));
    REQUIRE(lines[0].ends_with("; it moves as class 1"));
    REQUIRE(lines[1] == "3.550 path end #501 'commuter' 'Light Road': stops");
    REQUIRE(position(session, "commuter") == game::Vec3{6000, -3100, -782});
}

namespace {
// A root as prepare makes it, with a civilian walker, a squad member and walls: a wall 100 units
// thick in x and 1,000 long in y, a barrier as thick and 5,000 long, a depot of 600 by 200, and
// the sides and ends of a pen 400 units square.
void prepare_walking(const Root& root) {
    prepare(root);
    put(root, "Prototypes/walker.e4p", prototype_file("mod:Prototypes/walker.e4p", 9));
    put(root, "Prototypes/guard.e4p", prototype_file("mod:Prototypes/guard.e4p", 10));
    put(root, "Prototypes/wall.e4p", wall_file("mod:Prototypes/wall.e4p", 100, 1000, 200));
    put(root, "Prototypes/barrier.e4p", wall_file("mod:Prototypes/barrier.e4p", 100, 5000, 200));
    put(root, "Prototypes/depot.e4p", wall_file("mod:Prototypes/depot.e4p", 600, 200, 300));
    put(root, "Prototypes/side.e4p", wall_file("mod:Prototypes/side.e4p", 20, 420, 200));
    put(root, "Prototypes/end.e4p", wall_file("mod:Prototypes/end.e4p", 420, 20, 200));
}

// Mission 01's flat ground with a civilian walker at the origin, a squad member 100 units south,
// the objects given and the areas given, and an open area beside them, so that the map has
// navigation.
content::E4mMap walking_map(std::vector<content::E4mObject> objects, std::vector<content::E4mVirtualObject> areas = {}) {
    content::E4mMap map = yard();
    map.objects = {placed(16, 601, "walker", {0, 0, -782}), placed(16, 602, "guard", {0, -100, -782})};
    map.objects.insert(map.objects.end(), objects.begin(), objects.end());
    map.virtual_objects = std::move(areas);
    map.virtual_objects.push_back(area("Near", "Freely accessible", 900, 900, 1000, 1000));
    return map;
}

// Each tile's data, in the mesh's order.
std::vector<std::vector<unsigned char>> tiles_of(const game::WalkMesh& mesh) {
    std::vector<std::vector<unsigned char>> tiles;
    const dtNavMesh& navigation = *mesh.mesh;
    for (int i = 0; i < navigation.getMaxTiles(); ++i) {
        const dtMeshTile* tile = navigation.getTile(i);
        if (tile->header) tiles.emplace_back(tile->data, tile->data + tile->dataSize);
    }
    return tiles;
}

// Steps the world a tick at a time until an object's actions are done, at most a minute, checking
// each position.
template <typename Check>
void until_done(game::Session& session, std::string_view name, Check&& check) {
    const std::int64_t end = session.world().now_ms + 60'000;
    while (session.world().registry.all_of<game::Actions>(session.find_object(name))) {
        REQUIRE(session.world().now_ms < end);
        session.run_until(session.world().now_ms + 50);
        check(position(session, name));
    }
}
}

TEST_CASE("A person walks round a wall instead of through it, on a mesh that is the same whatever number of workers builds it") {
    const Root root("openem4-game-wall");
    prepare_walking(root);
    content::E4mMap map = walking_map({placed(2, 603, "wall", {300, 0, -782})});
    // The guard stands aside, within the box the mesh covers: where it stands it would hold the
    // walker going round the wall.
    map.objects[1].position = {0, 1000, -782};
    game::Session session({root.path}, map, "wall");
    session.load_commands();
    game::World& world = session.world();
    REQUIRE(with_word(world.trace, "walkable ground") == std::vector<std::string>{"0.000 walkable ground: 1 boxes of 1 objects; persons 676 tiles, 685 polygons; vehicles 324 tiles, 340 polygons"});

    const std::size_t before = world.trace.size();
    issue_now(session, "Walk", "walker", 600, 0);
    session.run_until(100);
    const std::vector<game::Vec3> route = via(session, "walker");
    REQUIRE(route.size() >= 3);
    REQUIRE(route.back() == game::Vec3{600, 0, -782});
    // Round one end of the wall. Recast simplifies the walkable edge by up to 1.3 cells, so a corner
    // may lie nearer the wall than the walker's radius.
    for (std::size_t i = 0; i + 1 < route.size(); ++i) REQUIRE(std::abs(route[i][1]) > 500);
    until_done(session, "walker", [](game::Vec3 at) { REQUIRE_FALSE((at[0] > 250 && at[0] < 350 && std::abs(at[1]) < 500)); });
    REQUIRE(with_word(lines_from(world, before), "'walker' action 1") == std::vector<std::string>{
                "0.000 push #601 'walker' action 1 move to (600.00, 0.00, -782.00) flag true newlist queue [1]",
                "0.050 start #601 'walker' action 1 move from (0.00, 0.00, -782.00) to (600.00, 0.00, -782.00)",
                // 600 units straight; round the wall, 1,266.
                "0.100 route #601 'walker' action 1 over the ground: 4 points, 1274.22 units",
                "12.800 finish #601 'walker' action 1 move at (600.00, 0.00, -782.00)",
            });

    const std::vector<std::vector<unsigned char>> reference = tiles_of(*world.navigation->persons);
    REQUIRE(reference.size() == world.navigation->persons->tiles);
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, std::size_t{16}}) {
        jobs::Scheduler scheduler(workers);
        game::Session other({root.path}, map, "wall", &scheduler);
        CHECK(tiles_of(*other.world().navigation->persons) == reference);
        CHECK(tiles_of(*other.world().navigation->vehicles) == tiles_of(*world.navigation->vehicles));
    }
}

TEST_CASE("A person sent to a point far above the ground walks to the ground below it") {
    const Root root("openem4-game-field");
    prepare_walking(root);
    root.write("Game/Command/field.script", "object ToField : CommandScript { ToField() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) "
                                            "{ Caller->PushActionMove(ACTION_NEWLIST, Vector(300, 0, -282)); } };\n");
    content::E4mMap map = walking_map({});
    map.objects[0].commands.push_back("ToField");
    game::Session session({root.path}, map, "field");
    session.load_commands();
    issue_now(session, "ToField", "walker", 0, 0);
    session.run_until(10000);
    CHECK(position(session, "walker") == game::Vec3{300, 0, -782});
}

// FindFreePosition's ground: a point in the middle of the wall, 100 units thick, moves to the
// walkable ground beside it, beyond the persons' radius from its face; within 30 units there is
// none.
TEST_CASE("The nearest walkable point to a point inside a wall lies beside the wall, and none lies near enough within a small reach") {
    const Root root("openem4-game-nearest");
    prepare_walking(root);
    game::Session session({root.path}, walking_map({placed(2, 603, "wall", {300, 0, -782})}), "wall");
    const game::World& world = session.world();
    const game::Navigation& navigation = *world.navigation;
    const std::optional<game::Vec3> beside = game::nearest_walkable(navigation.heights, *navigation.persons, {300, 0, -782}, 200, 400);
    REQUIRE(beside);
    CHECK(std::abs((*beside)[0] - 300) >= 70);
    CHECK(std::abs((*beside)[0] - 300) <= 90);
    CHECK(std::abs((*beside)[1]) < 1);
    CHECK((*beside)[2] == -782);
    CHECK_FALSE(game::nearest_walkable(navigation.heights, *navigation.persons, {300, 0, -782}, 30, 400));
}

TEST_CASE("A fence closed to civilians sends a civilian round it while a squad member walks through") {
    const Root root("openem4-game-fence");
    prepare_walking(root);
    game::Session session({root.path}, walking_map({}, {area("Fence", "Fence", 250, -500, 350, 500)}), "fence");
    session.load_commands();
    game::World& world = session.world();
    issue_now(session, "Walk", "walker", 600, 0);
    issue_now(session, "Walk", "guard", 600, -100);
    session.run_until(100);
    REQUIRE(via(session, "guard") == std::vector<game::Vec3>{{600, -100, -782}});
    REQUIRE(via(session, "walker").size() >= 3);
    const game::Area& fence = world.navigation->areas[0];
    float deepest = 0;
    until_done(session, "walker", [&](game::Vec3 at) {
        if (game::inside(fence.outline, at)) deepest = std::max(deepest, std::min({at[0] - 250, 350 - at[0], 500 - std::abs(at[1])}));
    });
    // It keeps out of the fence but for less than a cell of the mesh, 10 units.
    REQUIRE(deepest < 10);
    REQUIRE(position(session, "walker") == game::Vec3{600, 0, -782});
}

TEST_CASE("Grass halves a civilian's speed") {
    const Root root("openem4-game-grass");
    prepare_walking(root);
    game::Session session({root.path}, walking_map({}, {area("Grass", "Grass", 200, -1000, 400, 1000)}), "grass");
    session.load_commands();
    game::World& world = session.world();
    issue_now(session, "Walk", "walker", 600, 0);
    std::vector<float> steps;
    float last = 0;
    until_done(session, "walker", [&](game::Vec3 at) {
        steps.push_back(at[0] - last);
        last = at[0];
    });
    // 5 units a tick on the ground either side, 2.5 on the grass; the route itself is straight.
    REQUIRE(std::ranges::count(steps, 5.0f) == 80);
    REQUIRE(std::ranges::count(steps, 2.5f) == 80);
    REQUIRE(with_word(world.trace, "'walker' action 1").back() == "8.050 finish #601 'walker' action 1 move at (600.00, 0.00, -782.00)");
}

TEST_CASE("A target walled in all round fails loudly, and the walker stays where it stands") {
    const Root root("openem4-game-pen");
    prepare_walking(root);
    game::Session session({root.path},
                          walking_map({placed(2, 603, "side", {1000, 0, -782}), placed(2, 604, "side", {1400, 0, -782}), placed(2, 605, "end", {1200, 200, -782}),
                                       placed(2, 606, "end", {1200, -200, -782})}),
                          "pen");
    session.load_commands();
    const std::size_t before = session.world().trace.size();
    issue_now(session, "Walk", "walker", 1200, 0);
    session.run_until(100);
    REQUIRE(with_word(lines_from(session.world(), before), " fail ") ==
            std::vector<std::string>{
                "0.100 fail #601 'walker' action 1 move: no route to (1200.00, 0.00, -782.00): no way over the ground joins the start to the target",
    });
    REQUIRE(position(session, "walker") == game::Vec3{0, 0, -782});
    REQUIRE_FALSE(session.world().registry.all_of<game::Actions>(session.find_object("walker")));
}

TEST_CASE("A door a script unlocks changes a person's route already asked for") {
    const Root root("openem4-game-door");
    prepare_walking(root);
    // Barriers across the whole map but for a gap 100 units wide, and a locked door in the gap.
    std::vector<content::E4mObject> barriers;
    for (const float y : {2550.0f, 7550.0f, 12550.0f, 14500.0f}) {
        const auto id = static_cast<std::uint32_t>(603 + barriers.size());
        barriers.push_back(placed(2, id, "barrier", {300, y, -782}));
        barriers.push_back(placed(2, id + 1, "barrier", {300, -y, -782}));
    }
    const content::E4mMap map = walking_map(barriers, {area("Gate", "Locked", 250, -50, 350, 50)});
    game::Session session({root.path}, map, "door");
    session.load_commands();
    game::World& world = session.world();
    const std::size_t before = world.trace.size();

    SECTION("locked, there is no way through") {
        issue_now(session, "Walk", "walker", 600, 0);
        session.run_until(150);
        REQUIRE(with_word(lines_from(world, before), " fail ") == std::vector<std::string>{
                    "0.100 fail #601 'walker' action 1 move: no route to (600.00, 0.00, -782.00): every way over the ground crosses an area its class may not enter",
        });
    }
    SECTION("unlocked in the tick the move asks for its route") {
        session.issue("Walk", "walker", 600, 0);
        session.issue("OpenGate", "walker", 0, 0, 50);
        session.run_until(100);
        REQUIRE(with_word(lines_from(world, before), " route ") == std::vector<std::string>{
                    "0.100 discard route for #601 'walker' action 1: the topology changed since it was asked for; asking again",
                    "0.100 route #601 'walker' action 1 over the ground: 1 points, 600.00 units",
                });
        session.run_until(7000);
        REQUIRE(position(session, "walker") == game::Vec3{600, 0, -782});
    }
}

TEST_CASE("A vehicle drives round a building to reach the street") {
    const Root root("openem4-game-depot");
    prepare_walking(root);
    content::E4mMap map = ladder();
    // South of the south street, behind a depot from x -4300 to -3700 and y -500 to -300.
    map.objects[0].position = {-4000, -800, -782};
    map.objects.push_back(placed(2, 303, "depot", {-4000, -400, -782}));
    game::Session session({root.path}, map, "depot");
    session.load_commands();
    issue_now(session, "Walk", "car", 500, -150);
    session.run_until(100);
    const std::vector<game::Vec3> route = via(session, "car");
    // Round a corner of the depot, the car's radius clear of it, then along the eastbound lane.
    const auto corner = std::ranges::find_if(route, [](const game::Vec3& point) { return point[0] <= -4345 || point[0] >= -3655; });
    REQUIRE(corner != route.end());
    REQUIRE((*corner)[1] < -300);
    REQUIRE(std::ranges::find(route, game::Vec3{500, -100, -782}) != route.end());
    REQUIRE(route.back() == game::Vec3{500, -150, -782});
    until_done(session, "car", [](game::Vec3 at) { REQUIRE_FALSE((at[0] > -4300 && at[0] < -3700 && at[1] > -500 && at[1] < -300)); });
    REQUIRE(position(session, "car") == game::Vec3{500, -150, -782});
}

// Seven walls along y -150, across the whole map, stand between
// the car and the south and west streets, the nearest to it in a straight line. Over the ground it
// reaches the middle street, which runs on south of the walls, and joins it there.
TEST_CASE("A vehicle joins the nearest street it can reach over the ground when a wall shuts it off from the nearest one") {
    const Root root("openem4-game-reach");
    prepare_walking(root);
    content::E4mMap map = ladder();
    map.objects[0].position = {-1000, -300, -782};
    for (int i = -3; i <= 3; ++i) {
        content::E4mObject wall = placed(2, static_cast<std::uint32_t>(310 + i), "barrier", {4900.0f * static_cast<float>(i), -150, -782});
        wall.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};
        map.objects.push_back(wall);
    }
    game::Session session({root.path}, map, "reach");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "Walk", "car", 500, 3600);
    session.run_until(100);
    REQUIRE(with_word(world.trace, "fail #301").empty());
    const std::vector<game::Vec3> route = via(session, "car");
    REQUIRE_FALSE(route.empty());
    // It joins the middle street's lane south of the wall, never crossing the wall to the south street.
    const auto joined = std::ranges::find_if(route, [](const game::Vec3& point) { return std::abs(point[0]) <= 100 && point[1] < -200; });
    CHECK(joined != route.end());
    for (auto point = route.begin(); point != joined; ++point) CHECK((*point)[1] < -200);
    CHECK(route.back() == game::Vec3{500, 3600, -782});
}

TEST_CASE("Objects with a physics shape, persons and vehicles have bodies, which go with deletes and unloads") {
    const Root root("openem4-game-bodies");
    root.write("Game/Command/rules.script", std::string(rules) + R"(
object Failing : CommandScript
{
	Failing() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Game::RemoveGameObject(gKept);
		Game::CreateObject("mod:Prototypes/box.e4p", "box");
		gKept->PushActionWait(ACTION_NEWLIST, 1.f);
	}
};
)");
    put(root, "Prototypes/crate.e4p", wall_file("mod:Prototypes/crate.e4p", 60, 60, 40));
    put(root, "Prototypes/box.e4p", wall_file("mod:Prototypes/box.e4p", 30, 30, 30));
    // A path gives the map navigation, and so a collision world; yard's walker, van and crate stand
    // off it.
    content::E4mMap map = yard();
    content::E4mPath road{};
    road.name = "Road";
    road.points = {{3000, 3000, -782}, {4000, 3000, -782}};
    road.lane_offsets = {100};
    road.speed = 8;
    map.paths = {road};
    game::Session session({root.path}, map, "bodies");
    session.load_commands();
    game::World& world = session.world();
    REQUIRE(std::ranges::find(world.trace, "0.000 collision: bodies for 1 objects and 2 persons and vehicles, 3 shapes") != world.trace.end());
    const auto bodies = [&] { return std::pair(world.collision->stills(), world.collision->movers()); };
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(1, 2));
    // The van has no prototype file, so a cylinder; it faces its rotation's x axis, here none.
    REQUIRE(session.capture().find("entity 2 vehicle #102 'van' 'mod:Prototypes/van.e4p' at 43fa0000 43fa0000 c4438000 class 1 facing 3f800000 00000000 commands 'Walk'\n") != std::string::npos);

    issue_now(session, "Make", "walker", 0, 0);
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(2, 2));
    issue_now(session, "Take", "walker", "crate");
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(1, 2));

    // A callback that deletes the van and creates a box, then fails.
    issue_now(session, "KeepTarget", "walker", "van");
    issue_now(session, "Failing", "walker", 0, 0);
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(2, 1));
    issue_now(session, "Vanish", "walker", 0, 0);
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(2, 0));

    session.unload_world();
    REQUIRE(world.collision == nullptr);
    REQUIRE(world.registry.storage<game::Body>().empty());
    // The next world has the bodies a fresh one has.
    session.load_world({root.path}, map, "bodies");
    REQUIRE(bodies() == std::pair<std::size_t, std::size_t>(1, 2));
    // A map without navigation has no collision world.
    session.load_world({root.path}, yard(), "yard");
    REQUIRE(world.collision == nullptr);
}

namespace {
// The lines of a trace from a time on that tell of contact.
std::vector<std::string> contact_lines(const game::World& world) {
    std::vector<std::string> lines;
    for (const std::string& line : world.trace) {
        if (line.find(" halt ") != std::string::npos || line.find(" pass ") != std::string::npos || line.find(" go on ") != std::string::npos) lines.push_back(line);
    }
    return lines;
}

// The walker and the guard of walking_map, the guard standing where given.
content::E4mMap meeting_map(std::array<float, 3> guard) {
    content::E4mMap map = walking_map({});
    map.objects[1].position = guard;
    return map;
}
}

TEST_CASE("A person stops the gap short of one that came to stand in its way, goes on when it leaves, and otherwise walks round it after 0.8 seconds") {
    const Root root("openem4-game-halt");
    prepare_walking(root);
    game::Session session({root.path}, meeting_map({500, 300, -782}), "halt");
    session.load_commands();
    game::World& world = session.world();
    // The guard is on its way when the walker's route is planned, which goes round those that stand.
    session.move("guard", 500, 0);
    session.run_until(100);
    session.move("walker", 1000, 0);
    session.run_until(4700);
    // Cylinders of radius 20 touch with their centres 40 apart; the walker stops 20 short of that.
    REQUIRE(contact_lines(world) == std::vector<std::string>{"4.550 halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)"});
    REQUIRE(std::abs(position(session, "walker")[0] - 440) < 0.01f);
    REQUIRE(session.capture().find("  waiting behind 2 since 4550 through\n") != std::string::npos);

    SECTION("the guard leaves") {
        session.move("guard", 500, 1000);
        session.run_until(15000);
        REQUIRE(with_word(world.trace, " replan ").empty());
        REQUIRE(contact_lines(world) == std::vector<std::string>{
                    "4.550 halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)",
                    "5.150 go on #601 'walker'",
                });
        REQUIRE(position(session, "walker") == game::Vec3{1000, 0, -782});
    }
    SECTION("the guard stays") {
        session.run_until(15000);
        REQUIRE(with_word(world.trace, " replan ") == std::vector<std::string>{"5.350 replan #601 'walker' action 2 round #602 'guard'"});
        REQUIRE(contact_lines(world) == std::vector<std::string>{
                    "4.550 halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)",
                    "5.400 go on #601 'walker'",
                });
        REQUIRE(position(session, "walker") == game::Vec3{1000, 0, -782});
    }
}

namespace {
// A mission whose OnCheckMoveCollision gives the answer named, and keeps who met whom.
std::string contact_mission(std::string_view answer) {
    return "int gMover;\nint gOther;\nobject Contact : MissionScript\n{\n\tContact() {}\n\tMoveCollCheck OnCheckMoveCollision(GameObject *Collider1, Actor *Collider2)\n\t{\n"
           "\t\tgMover = Collider1->GetID();\n\t\tgOther = Collider2->GetID();\n\t\treturn " +
           std::string(answer) + ";\n\t}\n};\n";
}
}

// A stroller on a path meets the guard standing on it. The mission hears of it after the movement
// pass and its answer holds from the next tick (chosen).
TEST_CASE("A mission's OnCheckMoveCollision hears whom a person on a path meets and lets it go round, through or no further") {
    const Root root("openem4-game-contact-check");
    prepare_walking(root);
    for (const std::string_view answer : {"MCC_HALT_CONTINUE", "MCC_IGNORE_CONTINUE", "MCC_HALT_DONE"}) {
        INFO(answer);
        root.write("Game/Mission/contact.script", contact_mission(answer));
        content::E4mMap map = meeting_map({500, 0, -782});
        content::E4mPath path{};
        path.name = "Promenade";
        path.points = {{0, 0, -782}, {1000, 0, -782}};
        path.lane_offsets = {0};
        path.speed = 2;
        map.paths = {path};
        map.objects[0] = placed(16, 601, "walker", {0, 0, -782}, "Promenade");
        game::Session session({root.path}, map, "contact");
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/contact.script");
        game::World& world = session.world();
        session.run_until(20000);
        REQUIRE_FALSE(session.failed());
        CHECK(with_word(world.trace, "4.400 enter Contact::OnCheckMoveCollision(#601 'walker', #602 'guard') [load 2]").size() == 1);
        CHECK(with_word(world.trace, "enter Contact::OnCheckMoveCollision").size() == 1);
        const std::string capture = session.capture();
        CHECK(capture.find("  gMover = int 601\n") != std::string::npos);
        CHECK(capture.find("  gOther = int 602\n") != std::string::npos);
        if (answer == "MCC_HALT_CONTINUE") {
            CHECK(contact_lines(world) == std::vector<std::string>{"4.400 halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)"});
            CHECK(with_word(world.trace, " route ") == std::vector<std::string>{"4.500 route #601 'walker' action 1 over the ground: 3 points, 580.91 units"});
            CHECK(with_word(world.trace, "10.350 path end #601 'walker' 'Promenade': stops").size() == 1);
        } else if (answer == "MCC_IGNORE_CONTINUE") {
            CHECK(contact_lines(world) == std::vector<std::string>{
                      "4.400 halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)",
                      "4.400 pass #601 'walker' through #602 'guard': the mission lets it",
                      "5.500 go on #601 'walker'",
                  });
            CHECK(with_word(world.trace, "10.000 path end #601 'walker' 'Promenade': stops").size() == 1);
        } else {
            CHECK(with_word(world.trace, "4.400 path stop #601 'walker': the mission ends its way").size() == 1);
            CHECK(std::abs(position(session, "walker")[0] - 440) < 0.01f);
        }
    }
}

TEST_CASE("A car stops the gap short of a parked truck's box, measured along the lane") {
    const Root root("openem4-game-queue");
    prepare(root);
    put(root, "Prototypes/car.e4p", wall_file("mod:Prototypes/car.e4p", 200, 80, 60, 1));
    put(root, "Prototypes/truck.e4p", wall_file("mod:Prototypes/truck.e4p", 300, 100, 120, 2));
    content::E4mMap map = ladder();
    map.objects[1].position = {0, -3000, -782};
    game::Session session({root.path}, map, "queue");
    session.load_commands();
    game::World& world = session.world();
    session.move("car", 4000, -100);
    session.run_until(1000);
    // Only once the car's way is planned, which else goes round where the truck will stand.
    session.move("truck", 0, -100);
    session.run_until(25000);
    // The car's front, 100 units ahead of it, stops 20 short of the truck's end, 150 from its
    // middle. Then it plans its way round the truck.
    REQUIRE(contact_lines(world).size() == 2);
    REQUIRE(contact_lines(world)[0].ends_with(" halt #301 'car' behind #302 'truck' at (-270.00, -100.00, -782.00)"));
    REQUIRE(contact_lines(world)[1].ends_with(" go on #301 'car'"));
    session.run_until(50000);
    REQUIRE(contact_lines(world).size() == 2);
    REQUIRE(position(session, "car") == game::Vec3{4000, -100, -782});
}

TEST_CASE("Two persons meeting head-on and two crossing resolve the same way on every run and worker count") {
    const Root root("openem4-game-meet");
    prepare_walking(root);
    // Head-on, the guard ordered a tick later: each is moving when the other's route is planned.
    const auto head_on = [&](jobs::Scheduler* scheduler) {
        game::Session session({root.path}, meeting_map({1000, 0, -782}), "meet", scheduler);
        session.load_commands();
        session.move("walker", 1000, 0);
        session.run_until(100);
        session.move("guard", 0, 0);
        session.run_until(15000);
        // The guard stood on the walker's target when it set out, so it stops beside it.
        REQUIRE(position(session, "walker") == game::Vec3{962.5f, 37.5f, -782});
        REQUIRE(position(session, "guard") == game::Vec3{0, 0, -782});
        return std::pair(contact_lines(session.world()), session.capture());
    };
    // Crossing: they come to the crossing point at one time.
    const auto crossing = [&](jobs::Scheduler* scheduler) {
        game::Session session({root.path}, meeting_map({500, -500, -782}), "cross", scheduler);
        session.load_commands();
        session.move("walker", 1000, 0);
        session.run_until(100);
        session.move("guard", 500, 500);
        session.run_until(15000);
        REQUIRE(position(session, "walker") == game::Vec3{1000, 0, -782});
        REQUIRE(position(session, "guard") == game::Vec3{500, 500, -782});
        return std::pair(contact_lines(session.world()), session.capture());
    };
    const auto meet = head_on(nullptr);
    // The walker steps first in each tick, so the guard is the first held. The walker starts round it,
    // is held in turn, and each then goes on once the way it planned again leads past the other.
    REQUIRE(meet.first == std::vector<std::string>{
                "4.850 halt #602 'guard' behind #601 'walker' at (535.00, 0.00, -782.00)",
                "4.900 halt #601 'walker' behind #602 'guard' at (480.08, 18.70, -782.00)",
                "5.700 go on #602 'guard'",
                "6.150 go on #601 'walker'",
            });
    const auto cross = crossing(nullptr);
    // The guard is held short of the walker's way until the walker is past it.
    REQUIRE(cross.first == std::vector<std::string>{
                "4.750 halt #602 'guard' behind #601 'walker' at (500.00, -45.00, -782.00)",
                "5.400 go on #602 'guard'",
            });
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, std::size_t{16}}) {
        jobs::Scheduler scheduler(workers);
        for (int run = 0; run < 3; ++run) {
            CHECK(head_on(&scheduler) == meet);
            CHECK(crossing(&scheduler) == cross);
        }
    }
}

TEST_CASE("A trigger reports a mover from the tick after its shape first overlaps the outline, or with the origin rule after its origin crosses it") {
    const Root root("openem4-game-trigger-shape");
    prepare_walking(root);
    put(root, "Prototypes/car.e4p", wall_file("mod:Prototypes/car.e4p", 200, 80, 60, 1));
    // The walker, a circle of radius 35 to a trigger, crosses a square 200 wide at 5 units a tick:
    // its origin is on the left edge at 3 s and on the right edge at 5 s, and its circle overlaps
    // the square from x = 270 at 2.7 s until x = 535 at 5.35 s.
    const auto walk = [&](bool shapes) {
        content::E4mMap map = meeting_map({0, 1000, -782});
        map.triggers = {square("gate", 300, -100, 500, 100)};
        game::Session session({root.path}, map, "gate");
        game::set_trigger_shapes(session.world(), shapes);
        session.move("walker", 1000, 0);
        session.run_until(12000);
        return with_word(session.world().trace, "trigger 'gate': #");
    };
    REQUIRE(walk(false) == std::vector<std::string>{"3.100 trigger 'gate': #601 'walker' entered", "5.100 trigger 'gate': #601 'walker' left"});
    REQUIRE(walk(true) == std::vector<std::string>{"2.800 trigger 'gate': #601 'walker' entered", "5.450 trigger 'gate': #601 'walker' left"});

    // The car's box reaches 100 units ahead of its origin: at 20 units a tick, five ticks earlier.
    const auto drive = [&](bool shapes) {
        content::E4mMap map = ladder();
        map.objects.pop_back();
        map.triggers = {square("gate", -4000, -300, -3800, 100)};
        game::Session session({root.path}, map, "gate");
        game::set_trigger_shapes(session.world(), shapes);
        session.move("car", 1000, -100);
        session.run_until(15000);
        const std::vector<std::string> lines = with_word(session.world().trace, "trigger 'gate': #301 'car' entered");
        REQUIRE(lines.size() == 1);
        return std::stoll(lines[0].substr(0, lines[0].find('.'))) * 1000 + std::stoll(lines[0].substr(lines[0].find('.') + 1, 3));
    };
    REQUIRE(drive(false) - drive(true) == 250);
}

TEST_CASE("Routes, detours, gates and paths give the same trace and captures serially and on any number of workers") {
    using std::chrono::nanoseconds;
    const Root root("openem4-game-routes-workers");
    prepare_walking(root);
    content::E4mMap map = ladder();
    map.virtual_objects = {area("Gate", "Barricade", 2800, -600, 3600, -200), area("Block", "Road Block", -4800, -300, -3200, 300)};
    content::E4mPath loop{};
    loop.name = "Ring";
    loop.mode = content::PathMode::loop;
    loop.points = {{-2000, 3000, -782}, {-1000, 3000, -782}, {-1000, 4000, -782}};
    loop.closed = true;
    loop.lane_offsets = {100, 100, 100};
    loop.speed = 7;
    map.paths = {loop};
    map.objects.push_back(placed(8, 303, "bus", {-2000, 2900, -782}, "Ring"));
    map.objects.push_back(placed(16, 304, "walker", {0, 3000, -782}));
    // A wall across the walker's way to the point it is sent to.
    map.objects.push_back(placed(2, 305, "wall", {250, 3250, -782}));
    struct Result {
        std::vector<std::string> trace;
        std::string middle, end;
        bool operator==(const Result&) const = default;
    };
    const auto run = [&](const std::function<void(game::Session&, std::int64_t)>& drive, jobs::Scheduler* scheduler) {
        game::Session session({root.path}, map, "ladder", scheduler);
        session.load_commands();
        session.issue("Walk", "car", 3150, -2800, 100);
        session.issue("Walk", "truck", -2000, -100, 100);
        session.issue("OpenGate", "walker", 0, 0, 150);
        session.issue("Walk", "walker", 500, 3500, 300);
        session.issue("Walk", "truck", 7600, 100, 4000);
        Result result;
        drive(session, 5000);
        result.middle = session.capture();
        drive(session, 12000);
        result.end = session.capture();
        result.trace = session.world().trace;
        return result;
    };
    const auto unframed = [](game::Session& session, std::int64_t until) { session.run_until(until); };
    const auto steady = [](game::Session& session, std::int64_t until) {
        while (session.world().now_ms < until) session.frame(nanoseconds(16'666'667), until);
    };
    const auto irregular = [](game::Session& session, std::int64_t until) {
        std::uint64_t seed = 11;
        for (int frame = 1; session.world().now_ms < until; ++frame) {
            session.frame(frame % 40 == 0 ? nanoseconds(1'500'000'000) : nanoseconds(100'000 + mix(seed) % 120'000'000), until);
        }
    };
    const Result reference = run(unframed, nullptr);
    REQUIRE(with_word(reference.trace, " discard ").size() == 2);
    REQUIRE(with_word(reference.trace, " by street").size() == 3);
    REQUIRE(with_word(reference.trace, " over the ground").size() == 1);
    REQUIRE(reference.end.find("  path 'Ring' forward next ") != std::string::npos);
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, cores}) {
        jobs::Scheduler scheduler(workers);
        INFO(workers << " workers");
        CHECK(run(unframed, &scheduler) == reference);
        CHECK(run(steady, &scheduler) == reference);
        CHECK(run(irregular, &scheduler) == reference);
    }
}

namespace {
// A prototype file of a person or vehicle: integer attributes on its root, and for a vehicle its
// doors, each an ActionType and a position in the model, as the installed prototypes hold them, and
// a light of each given lighttype.
std::string unit_file(std::string_view logical, const std::vector<std::pair<std::string, std::int32_t>>& attributes,
                      const std::vector<std::pair<std::int32_t, std::array<float, 3>>>& doors = {}, const std::vector<std::int32_t>& lights = {}) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    const auto open = [&](std::string_view name, std::uint32_t children) {
        u32(1);
        text(name);
        u32(children);
    };
    const auto integer = [&](std::string_view name, std::int32_t value) {
        text(name);
        u32(1);
        u32(static_cast<std::uint32_t>(value));
    };
    const auto real = [&](std::string_view name, float value) {
        text(name);
        u32(2);
        u32(std::bit_cast<std::uint32_t>(value));
    };
    text(logical);
    u32(1);
    open("Prototype", !doors.empty() + !lights.empty());
    if (!lights.empty()) {
        open("lights", static_cast<std::uint32_t>(lights.size()));
        for (const std::int32_t type : lights) {
            open("light", 0);
            u32(1);
            integer("lighttype", type);
        }
        u32(0);
    }
    if (!doors.empty()) {
        open("Doors", static_cast<std::uint32_t>(doors.size()));
        for (const auto& [action, at] : doors) {
            open("Child", 1);
            open("Door", 0);
            u32(1);
            integer("ActionType", action);
            u32(3);
            real("PosX", at[0]);
            real("PosY", at[1]);
            real("PosZ", at[2]);
        }
        u32(0);
    }
    u32(static_cast<std::uint32_t>(attributes.size()));
    for (const auto& [name, value] : attributes) integer(name, value);
    return out;
}

// Written for these tests: getting into and out of a vehicle as the installed EnterCar and
// EmptyCar do, seating at once as dispatch scripts do, and the object model's wrappers and casts.
constexpr std::string_view cabin_orders = R"(
bool gPersonOfVehicle;
bool gVehicleOfVehicle;
bool gObjectOfPerson;
int gID;
int gRole;
int gType;
int gFree;
int gCar;
GameObject gKept;

object Board : CommandScript
{
	Board() { SetValidTargets(ACTOR_VEHICLE); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		Vehicle v(Target);
		gCar = p.GetEnteredCarID();
		gFree = v.GetFreePassengers();
		return p.IsValid() && v.IsValid() && gFree > 0;
	}
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_PASSENGERDOOR);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionEnterCar(ACTION_APPEND, Target);
	}
};
object Climb : CommandScript
{
	Climb() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionEnterCar(ACTION_NEWLIST, Target); }
};
object Unload : CommandScript
{
	Unload() { SetValidTargets(ACTOR_VEHICLE); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Caller);
		return v.GetNumPassengers() > 0;
	}
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Caller);
		PersonList seated = v.GetPassengers();
		for (int i = 0; i < seated.GetNumPersons(); i++) seated.GetPerson(i)->PushActionLeaveCar(ACTION_NEWLIST, Target);
	}
};
object Seat : CommandScript
{
	Seat() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		Person p(Caller);
		v.AddPassenger(&p);
		gCar = p.GetEnteredCarID();
	}
};
object SeatBadly : CommandScript
{
	SeatBadly() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		Person p(Caller);
		v.SetMaxPassengers(3);
		v.AddPassenger(&p);
		Missing();
	}
};
object Scrap : CommandScript
{
	Scrap() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject doomed(Target);
		Game::RemoveGameObject(&doomed);
	}
};
object Away : CommandScript
{
	Away() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionDeleteOwner(ACTION_NEWLIST); }
};
object Drive : CommandScript
{
	Drive() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, Vector(2000, 0, -782), false); }
};
object Wrap : CommandScript
{
	Wrap() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person asPerson(Target);
		Vehicle asVehicle(Target);
		GameObject asObject(Caller);
		gPersonOfVehicle = asPerson.IsValid();
		gVehicleOfVehicle = asVehicle.IsValid();
		gObjectOfPerson = asObject.IsValid();
		gID = asVehicle.GetID();
		gType = asVehicle.GetVehicleType();
		Person *back = (Person*)asObject;
		gRole = back->GetRole();
		gKept = asVehicle;
	}
};
object BadCast : CommandScript
{
	BadCast() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject *thing = Caller;
		Vehicle *wrong = (Vehicle*)thing;
	}
};
object UseKept : CommandScript
{
	UseKept() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { gID = gKept.GetID(); }
};
)";

// A flat map without navigation: three squad persons west of a van with two passenger seats and
// a car further west. The van's passenger door is at its front left, its rear door at its back
// right; the car has no doors.
content::E4mMap car_park() {
    content::E4mMap map = yard();
    const std::vector<std::string> person_commands{"Board", "Climb", "Seat", "SeatBadly", "Scrap", "Wrap", "BadCast", "UseKept"};
    const std::vector<std::string> vehicle_commands{"Unload", "Drive", "Away", "Wrap", "Scrap"};
    map.objects = {placed(16, 701, "driver", {0, 0, -782}), placed(16, 702, "mate", {0, -200, -782}), placed(16, 703, "third", {0, 200, -782}),
                   placed(8, 704, "van", {500, 0, -782}), placed(8, 705, "car", {-1000, 0, -782})};
    for (content::E4mObject& object : map.objects) object.commands = object.type == 16 ? person_commands : vehicle_commands;
    return map;
}

void prepare_car_park(const Root& root) {
    root.write("Game/Command/cabin.script", cabin_orders);
    for (const char* name : {"driver", "mate", "third"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    put(root, "Prototypes/van.e4p", unit_file("mod:Prototypes/van.e4p", {{"TaskType", 17}, {"NumPassengers", 2}, {"NumTransports", 1}}, {{2, {60, -40, 50}}, {3, {-100, 40, 60}}}));
    put(root, "Prototypes/car.e4p", unit_file("mod:Prototypes/car.e4p", {{"TaskType", 27}, {"NumPassengers", 1}, {"NumTransports", 0}}));
}

// The lines of a trace about getting in, out and turning.
std::vector<std::string> cabin_lines(const game::World& world, std::size_t start = 0) {
    std::vector<std::string> lines;
    for (std::size_t i = start; i < world.trace.size(); ++i) {
        const std::string& line = world.trace[i];
        const std::string_view body = std::string_view(line).substr(line.find(' ') + 1);
        for (const char* word : {"enter #", "leave #", "turn #", "unseat ", "seats ", "delete #", "fail ", "error ", "rollback "}) {
            if (body.starts_with(word)) {
                lines.push_back(line);
                break;
            }
        }
    }
    return lines;
}

// The value a capture gives a script global, as "name = value".
std::string global(const std::string& capture, std::string_view name) {
    const std::size_t at = capture.find("  " + std::string(name) + " = ");
    REQUIRE(at != std::string::npos);
    const std::size_t end = capture.find('\n', at);
    return capture.substr(at + 2, end - at - 2);
}
}

namespace {
// Written for these tests: what the actor lists of a name hold, and a call a trigger does not answer.
constexpr std::string_view actor_orders = R"(
int gNone;
int gDepot;
int gNamed;
int gTriggerType;
int gNamedType;
int gDepotID;
bool gArea;
bool gPath;
bool gObject;
bool gPerson;
bool gVehicle;
object Actors : CommandScript
{
	Actors() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList none = Game::GetActors("nobody");
		gNone = none.GetNumActors();
		ActorList depot = Game::GetActors("depot");
		gDepot = depot.GetNumActors();
		gArea = depot.GetActor(0)->GetType() == ACTOR_VIRTUAL;
		gTriggerType = depot.GetActor(1)->GetType();
		gPath = depot.GetActor(2)->GetType() == ACTOR_PATH;
		gObject = depot.GetActor(3)->GetType() == ACTOR_OBJECT;
		GameObject shed(depot.GetActor(3));
		gDepotID = shed.GetID();
		ActorList walker = Game::GetActors("WALKER");
		gPerson = walker.GetNumActors() == 1 && walker.GetActor(0)->GetType() == ACTOR_PERSON;
		ActorList van = Game::GetActors("Van");
		gVehicle = van.GetNumActors() == 1 && van.GetActor(0)->GetType() == ACTOR_VEHICLE;
		ActorList named("Depot");
		gNamed = named.GetNumActors();
		gNamedType = named.GetActor(1)->GetType();
	}
};
object AskTrigger : CommandScript
{
	AskTrigger() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList depot = Game::GetActors("depot");
		Vector at = depot.GetActor(1)->GetPosition();
	}
};
)";
}

// As the first probe run showed on the original (inventory section 8): Game::GetActors gives the
// actors of a name whatever their kind, compared without case, and a trigger's type is 2048. The
// order of kinds sharing a name was not observed; the test pins the one session.cpp states.
TEST_CASE("Game::GetActors and an ActorList of a name hold every actor of the name: virtual objects, triggers, paths, objects, persons and vehicles") {
    const Root root("openem4-game-actors");
    root.write("Game/Command/actors.script", actor_orders);
    put(root, "Specs/terrain.xml", test_terrains);
    // A virtual object, a trigger, a path and an object share a name, each written in its own case.
    content::E4mMap map = yard();
    map.objects.push_back(placed(2, 104, "Depot", {-200, 300, -782}));
    map.virtual_objects = {area("DEPOT", "Freely accessible", 2000, 2000, 2200, 2200)};
    map.triggers = {square("depot", 3000, 2000, 3200, 2200)};
    content::E4mPath lane{};
    lane.name = "dePot";
    lane.points = {{4000, 2000, -782}, {4000, 3000, -782}};
    lane.lane_offsets = {100};
    lane.speed = 8;
    map.paths = {lane};
    game::Session session({root.path}, map, "actors");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "Actors", "walker", 0, 0);
    const std::string capture = session.capture();
    CHECK(global(capture, "gNone") == "gNone = int 0");
    CHECK(global(capture, "gDepot") == "gDepot = int 4");
    CHECK(global(capture, "gArea") == "gArea = true");
    CHECK(global(capture, "gTriggerType") == "gTriggerType = int 2048");
    CHECK(global(capture, "gPath") == "gPath = true");
    CHECK(global(capture, "gObject") == "gObject = true");
    CHECK(global(capture, "gDepotID") == "gDepotID = int 104");
    CHECK(global(capture, "gPerson") == "gPerson = true");
    CHECK(global(capture, "gVehicle") == "gVehicle = true");
    // Constructed from the name, the same list.
    CHECK(global(capture, "gNamed") == "gNamed = int 4");
    CHECK(global(capture, "gNamedType") == "gNamedType = int 2048");

    // A call a trigger does not answer fails, as it does on a virtual object.
    const std::size_t before = world.trace.size();
    issue_now(session, "AskTrigger", "walker", 0, 0);
    const std::vector<std::string> lines = lines_from(world, before, false);
    CHECK(with_word(lines, "the object is not an object on the map in 'Actor::GetPosition'").size() == 1);
}

namespace {
// Written for these tests: reading and changing the selection from a command.
constexpr std::string_view selection_orders = R"(
int gCount;
int gListed;
int gFirst;
bool gWas;
object Pick : CommandScript
{
	Pick() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObjectList chosen = Game::GetSelectedGameObjects();
		gListed = chosen.GetNumObjects();
		gCount = Game::GetNumSelectedGameObjects();
		gFirst = chosen.GetObject(0)->GetID();
		gWas = Caller->IsSelected();
		Caller->Deselect();
		GameObject t(Target);
		t.Select();
	}
};
object Shy : CommandScript
{
	Shy() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject t(Target); t.SetSelectable(false); }
};
object PickBadly : CommandScript
{
	PickBadly() { SetValidTargets(ACTOR_VEHICLE | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject t(Target);
		t.SetSelectable(true);
		t.Select();
		Caller->Deselect();
		Missing();
	}
};
)";
}

TEST_CASE("The player selects squad units, orders go to the selection, scripts read and change it, and deleted or seated units leave it") {
    const Root root("openem4-game-selection");
    prepare_car_park(root);
    root.write("Game/Command/selection.script", selection_orders);
    game::Session session({root.path}, car_park(), "car park");
    session.load_commands();
    const game::World& world = session.world();
    const auto selected = [&] {
        std::vector<std::string> names;
        for (const game::Entity entity : world.selection) names.push_back(world.registry.get<game::Identity>(entity).name);
        return names;
    };
    // Squad members and the van, a squad vehicle, are selectable; the car, a civil car with a
    // driver, is not.
    const std::string capture = session.capture();
    CHECK(capture.find("'driver' 'mod:Prototypes/driver.e4p' at 00000000 00000000 c4438000 selectable") != std::string::npos);
    CHECK(capture.find("'car' 'mod:Prototypes/car.e4p' at c47a0000 00000000 c4438000 commands") != std::string::npos);
    CHECK(capture.find("\nselection\n") != std::string::npos);

    session.select({"driver", "van", "car", "mate"}, 1000);
    session.run_until(1000);
    CHECK(selected() == std::vector<std::string>{"driver", "van", "mate"});
    CHECK(std::ranges::contains(world.trace, std::string("1.000 select #705 'car' refused: #705 'car' is not selectable")));
    CHECK(session.capture().find("\nselection 1 4 2\n") != std::string::npos);

    // A move to the selection goes to each selected, in the order selected.
    session.move("selection", 100, 300, 1500);
    session.run_until(1500);
    CHECK(with_word(world.trace, "1.500 order ") == std::vector<std::string>{
                "1.500 order #701 'driver' to move to (100.00, 300.00, -782.00)",
                "1.500 order #704 'van' to move to (100.00, 300.00, -782.00)",
                "1.500 order #702 'mate' to move to (100.00, 300.00, -782.00)",
            });

    // A script reads the selection and changes it.
    issue_now(session, "Pick", "driver", "third");
    CHECK(global(session.capture(), "gListed") == "gListed = int 3");
    CHECK(global(session.capture(), "gCount") == "gCount = int 3");
    CHECK(global(session.capture(), "gFirst") == "gFirst = int 701");
    CHECK(global(session.capture(), "gWas") == "gWas = true");
    CHECK(selected() == std::vector<std::string>{"van", "mate", "third"});

    // A callback that fails leaves the selection as it had it when it failed.
    const std::size_t before = world.trace.size();
    issue_now(session, "PickBadly", "van", "car");
    const std::vector<std::string> lines = lines_from(world, before, false);
    CHECK(std::ranges::find(lines, "select #705 'car' (Select)") != lines.end());
    CHECK(std::ranges::find(lines, "deselect #704 'van': Deselect") != lines.end());
    CHECK(selected() == std::vector<std::string>{"mate", "third", "car"});

    // Seated or deleted, a unit leaves the selection. Made unselectable it stays.
    issue_now(session, "Shy", "driver", "mate");
    issue_now(session, "Seat", "third", "van");
    issue_now(session, "Scrap", "driver", "car");
    CHECK(selected() == std::vector<std::string>{"mate"});
    CHECK(with_word(world.trace, "deselect") == std::vector<std::string>{
                "1.500 deselect #701 'driver': Deselect",
                "1.500 deselect #704 'van': Deselect",
                "1.500 deselect #703 'third': it got into #704 'van'",
                "1.500 deselect #705 'car': deleted",
            });
    // An order to an empty selection goes nowhere, traced.
    session.select({}, 1900);
    session.move("selection", 0, 0, 2000);
    session.run_until(2000);
    CHECK(world.trace.back() == "2.000 order to move to the selection: nothing is selected");
    REQUIRE(session.failed());
}

namespace {
// Written for these tests: unit files, a campaign spec, a freeplay base and parameters, and a
// mission that keeps what it hears of arriving units, in the installed files' layout.
std::string unit_xml(std::string_view id, std::string_view prototype, std::string_view campaign, std::string_view freeplay, std::string_view rest) {
    const std::string block = "<prototype name=\"" + std::string(prototype) + "\" />" + std::string(rest);
    return "<unit id=\"" + std::string(id) + "\">\n<campaign><missions value=\"" + std::string(campaign) + "\">" + block + "</missions></campaign>\n<freeplay><missions value=\"" +
           std::string(freeplay) + "\">" + block + "</missions></freeplay>\n</unit>\n";
}

void prepare_dispatch(const Root& root) {
    put(root, "Specs/campaign.xml", "<campaign><mission name=\"DEPOT\" index=\"3\" budget=\"2000\" map=\"mod:Maps/depot.e4m\" /></campaign>");
    put(root, "Specs/fp_params_endless.xml", "<freeplayparameters>\n<!-- written for the tests -->\n<SellFactor value=\"0.5\"/><StartBudget value=\"5000\"/></freeplayparameters>");
    put(root, "Specs/freeplaybase.xml", "<freeplaybase><vehicle prototype=\"mod:Prototypes/pumper.e4p\" count=\"1\" /></freeplaybase>");
    const std::string pumper_rest = "<price value=\"900\" /><space value=\"3\" /><loadspace value=\"0\" /><personnel><unit id=\"HOSEMAN\"><defaultcount value=\"2\" /></unit><unit id=\"MEDIC\" /></personnel>";
    put(root, "Units/Vehicles/Test/010PUMPER/unit.xml", unit_xml("PUMPER", "mod:Prototypes/pumper.e4p", "2 3", "22", pumper_rest));
    put(root, "Units/Vehicles/Test/020CAB/unit.xml", unit_xml("CAB", "mod:Prototypes/cab.e4p", "3", "22", "<price value=\"300\" /><space value=\"1\" />"));
    put(root, "Units/Vehicles/Test/030SECRET/unit.xml", unit_xml("SECRET", "mod:Prototypes/cab.e4p", "3", "22", "<price value=\"1\" /><hidden value=\"1\" />"));
    put(root, "Units/Vehicles/Test/040LATE/unit.xml", unit_xml("LATE", "mod:Prototypes/cab.e4p", "4", "", "<price value=\"1\" />"));
    put(root, "Units/Vehicles/Test/050BOAT/unit.xml", unit_xml("BOAT", "mod:Prototypes/boat.e4p", "3", "22", "<price value=\"1\" />"));
    put(root, "Units/Personnel/Test/010HOSEMAN/unit.xml", unit_xml("HOSEMAN", "mod:Prototypes/hoseman.e4p", "3", "22", "<price value=\"40\" /><space value=\"1\" />"));
    put(root, "Prototypes/pumper.e4p", unit_file("mod:Prototypes/pumper.e4p", {{"TaskType", 8}}));
    put(root, "Prototypes/cab.e4p", unit_file("mod:Prototypes/cab.e4p", {{"TaskType", 7}}));
    put(root, "Prototypes/boat.e4p", unit_file("mod:Prototypes/boat.e4p", {{"TaskType", 12}, {"TerrainClass", 5}}));
    put(root, "Prototypes/hoseman.e4p", unit_file("mod:Prototypes/hoseman.e4p", {{"Role", 2}}));
}

// A flat map without navigation: a ground entry for any vehicle west of the yard, one for the
// pumper's type south of it, and a ground exit to the east.
content::E4mMap depot() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 801, "clerk", {0, 0, -782})};
    map.entries_and_exits = {{false, content::VehicleKind::ground, {-2000, 0, -782}, {1, 0, 0}, 500, 500},
                             {false, content::VehicleKind::ground, {0, -2000, -782}, {0, 1, 0}, 300, 8},
                             {true, content::VehicleKind::ground, {3000, 0, -782}, {1, 0, 0}, 0, 500}};
    return map;
}

constexpr std::string_view arrivals_mission = R"(
int gVehicle;
int gSquad;
int gMoney;
object Arrivals : MissionScript
{
	void OnSquadVehicleArrived(Vehicle *v) { gVehicle = v->GetID(); gMoney = Mission::GetMoneyLeft(); }
	void OnSquadArrived(Person *p) { gSquad = gSquad + 1; }
};
)";

constexpr std::string_view buying_orders = R"(
object Buy : CommandScript
{
	Buy() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Mission::SetMoney(Mission::GetMoneyLeft() - 500);
		Vehicle v = Game::CreateVehicle("mod:Prototypes/pumper.e4p", "bought");
		Person p = Game::CreatePerson("mod:Prototypes/hoseman.e4p", "crew");
		v.SetMaxPassengers(1);
		v.AddPassenger(&p);
		v.SetPosition(Vector(100, 100, -782));
		v.Select();
	}
};
object BuyBadly : CommandScript
{
	BuyBadly() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Mission::SetMoney(0);
		Vehicle v = Game::CreateVehicle("mod:Prototypes/pumper.e4p", "bought");
		Person p = Game::CreatePerson("mod:Prototypes/hoseman.e4p", "crew");
		v.SetMaxPassengers(1);
		v.AddPassenger(&p);
		v.SetPosition(Vector(100, 100, -782));
		v.Select();
		Missing();
	}
};
)";
}

TEST_CASE("A called unit is charged with its crew, comes in at its entry point after its travel, drives in and on to its target, and each refusal charges nothing") {
    const Root root("openem4-game-dispatch");
    prepare_dispatch(root);
    root.write("Game/Mission/arrivals.script", arrivals_mission);
    game::Session session({root.path}, depot(), "mod:Maps/depot.e4m");
    session.load_mission("mod:Scripts/Game/Mission/arrivals.script");
    const game::World& world = session.world();
    REQUIRE(std::ranges::contains(world.trace, std::string("0.000 units: 5 vehicles, 1 personnel")));
    REQUIRE(std::ranges::contains(world.trace, std::string("0.000 campaign mission 3: money 2000")));
    session.call("pumper", 500, 0, 1000);
    session.call("NOBODY", 0, 0, 1000);
    session.call("LATE", 0, 0, 1000);
    session.call("SECRET", 0, 0, 1000);
    session.call("BOAT", 0, 0, 1000);
    session.call("CAB", 0, 300, 1000);
    session.call("PUMPER", 0, 0, 1000);
    session.run_until(1000);
    CHECK(with_word(world.trace, "1.000 call ") == std::vector<std::string>{
                "1.000 call 1 'pumper' to (500.00, 0.00, -782.00)",
                "1.000 call 1 'pumper' from mod:Units/Vehicles/Test/010PUMPER/unit.xml arrives at 5.000 at the ground entry (0.00, -2000.00, -782.00)",
                "1.000 call 2 'NOBODY' to (0.00, 0.00, -782.00)",
                "1.000 call 2 'NOBODY' refused: no vehicle unit is named 'NOBODY'",
                "1.000 call 3 'LATE' to (0.00, 0.00, -782.00)",
                "1.000 call 3 'LATE' refused: it is not offered in campaign mission 3",
                "1.000 call 4 'SECRET' to (0.00, 0.00, -782.00)",
                "1.000 call 4 'SECRET' refused: the vehicle browser does not show it",
                "1.000 call 5 'BOAT' to (0.00, 0.00, -782.00)",
                "1.000 call 5 'BOAT' refused: the map has no entry point for sea vehicles of type 12",
                "1.000 call 6 'CAB' to (0.00, 300.00, -782.00)",
                "1.000 call 6 'CAB' from mod:Units/Vehicles/Test/020CAB/unit.xml arrives at 5.000 at the ground entry (-2000.00, 0.00, -782.00)",
                "1.000 call 7 'PUMPER' to (0.00, 0.00, -782.00)",
                "1.000 call 7 'PUMPER' refused: it costs 980 and 720 is left",
            });
    // The pumper with its two hosemen, then the cab; the refused calls charged nothing.
    CHECK(with_word(world.trace, "1.000 money ") == std::vector<std::string>{
                "1.000 money 2000 -> 1020: call 1 'pumper', vehicle 900, crew 80",
                "1.000 money 1020 -> 720: call 6 'CAB', vehicle 300, crew 0",
            });
    CHECK(session.capture().find("\ncall 3 'LATE' refused to ") != std::string::npos);

    session.run_until(6000);
    const std::string arrived = session.capture();
    CHECK(arrived.find("entity 2 vehicle #802 'PUMPER' 'mod:Prototypes/pumper.e4p' at 00000000 c4e24000 c4438000 selectable") != std::string::npos);
    CHECK(arrived.find("  occupants passengers 3 4 transports\n") != std::string::npos);
    CHECK(arrived.find("\ncall 1 'pumper' arrived to ") != std::string::npos);
    // The mission hears of each vehicle and each crew member as it arrives.
    CHECK(global(arrived, "gVehicle") == "gVehicle = int 805");
    CHECK(global(arrived, "gSquad") == "gSquad = int 2");
    CHECK(global(arrived, "gMoney") == "gMoney = int 720");
    // The pumper drives 300 units north from its entry in a straight line, then on to its target;
    // its crew ride with it.
    session.run_until(30000);
    CHECK(position(session, "pumper") == game::Vec3{500, 0, -782});
    CHECK(position(session, "cab") == game::Vec3{0, 300, -782});
    CHECK(with_word(world.trace, " start #802 ").size() == 2);
    CHECK(std::ranges::contains(world.trace, std::string("5.050 start #802 'PUMPER' action 1 move from (0.00, -2000.00, -782.00) to (0.00, -1700.00, -782.00)")));
    REQUIRE_FALSE(session.failed());
}

TEST_CASE("A unit is called with the crew chosen, and one sent nowhere stops where its way in ends") {
    const Root root("openem4-game-crew");
    prepare_dispatch(root);
    game::Session session({root.path}, depot(), "mod:Maps/depot.e4m");
    const game::World& world = session.world();
    REQUIRE(session.offer("pumper", true)->space == 3);
    REQUIRE(session.offer("HOSEMAN", false)->price == 40);
    REQUIRE(session.offer("HOSEMAN", true) == nullptr);
    session.call({.unit = "PUMPER", .to = {}, .crew = {{"HOSEMAN", "hoseman", "HOSEMAN", "HOSEMAN"}}}, 1000);
    session.call({.unit = "PUMPER", .to = {}, .crew = {{"CLERK"}}}, 1000);
    session.call({.unit = "PUMPER", .to = {}, .crew = {{"HOSEMAN", "hoseman", "HOSEMAN"}}}, 1000);
    session.call({.unit = "PUMPER", .to = {{500, 0}}, .crew = {{}}}, 1000);
    session.run_until(1000);
    CHECK(std::ranges::contains(world.trace, std::string("1.000 call 1 'PUMPER' refused: its crew of 4 exceeds its 3 seats")));
    CHECK(std::ranges::contains(world.trace, std::string("1.000 call 2 'PUMPER' refused: it takes no 'CLERK'")));
    CHECK(std::ranges::contains(world.trace, std::string("1.000 call 3 'PUMPER' to the meeting point")));
    CHECK(with_word(world.trace, "1.000 money ") == std::vector<std::string>{
                "1.000 money 2000 -> 980: call 3 'PUMPER', vehicle 900, crew 120",
                "1.000 money 980 -> 80: call 4 'PUMPER', vehicle 900, crew 0",
            });
    CHECK(session.deployed("PUMPER") == 2);
    CHECK_FALSE(session.based("PUMPER"));

    // A save holds a crew and place chosen for a call that is not made yet.
    session.call({.unit = "PUMPER", .to = {}, .crew = {{"CLERK"}}}, 2000);
    const std::unique_ptr<game::Session> resumed = game::Session::resume({root.path}, depot(), "mod:Maps/depot.e4m", session.save(), "crew");
    resumed->run_until(2000);
    CHECK(std::ranges::contains(resumed->world().trace, std::string("2.000 call 5 'PUMPER' to the meeting point")));
    CHECK(std::ranges::contains(resumed->world().trace, std::string("2.000 call 5 'PUMPER' refused: it takes no 'CLERK'")));

    // The first, its three hosemen aboard, drives the entry's 300 units and stays there; the second,
    // with nobody aboard, drives on to its target.
    session.run_until(30000);
    CHECK(session.capture().find("  occupants passengers 3 4 5 transports\n") != std::string::npos);
    CHECK(position(session, "#802") == game::Vec3{0, -1700, -782});
    CHECK(position(session, "#806") == game::Vec3{500, 0, -782});
}

TEST_CASE("Units sent to the meeting point stop behind each other, and one that has left makes room") {
    const Root root("openem4-game-meeting");
    prepare_dispatch(root);
    content::E4mMap map = depot();
    map.entries_and_exits[0].length = 1500;
    game::Session session({root.path}, map, "mod:Maps/depot.e4m");
    for (const std::int64_t at : {1000, 1000, 20000}) session.call({.unit = "CAB", .to = {}, .crew = {}}, at);
    session.run_until(40000);
    CHECK(position(session, "#802") == game::Vec3{-500, 0, -782});
    CHECK(position(session, "#803") == game::Vec3{-1100, 0, -782});
    CHECK(position(session, "#804") == game::Vec3{-1700, 0, -782});
    // Only the last: the others would stand in the way of one that made for their places.
    session.move("#804", 0, 1000);
    session.run_until(60000);
    session.call({.unit = "CAB", .to = {}, .crew = {}});
    session.run_until(80000);
    CHECK(position(session, "#805") == game::Vec3{-1700, 0, -782});
}

TEST_CASE("A called vehicle with blue lights drives in with them on and its siren sounding, stands with the lights alone, and returns with neither") {
    const Root root("openem4-game-respond");
    prepare_dispatch(root);
    put(root, "Prototypes/pumper.e4p", unit_file("mod:Prototypes/pumper.e4p", {{"TaskType", 8}}, {}, {3, 2}));
    put(root, "Prototypes/cab.e4p", unit_file("mod:Prototypes/cab.e4p", {{"TaskType", 7}}, {}, {3}));
    game::Session session({root.path}, depot(), "mod:Maps/yard.e4m");
    session.call("PUMPER", 500, 0, 1000);
    session.call("CAB", 0, 300, 1000);
    session.send_home("PUMPER", 30000);
    session.run_until(40000);
    const game::World& world = session.world();
    CHECK(with_word(world.trace, " lights of ") ==
          std::vector<std::string>{"1.000 blue lights of #802 'PUMPER' switched on by call 1 'PUMPER'", "30.050 blue lights of #802 'PUMPER' switched off by its return to base"});
    std::vector<std::pair<std::int64_t, bool>> sirens;
    for (const game::Presented& call : session.presented()) {
        if (call.call == "siren") sirens.emplace_back(call.ms, std::get<bool>(call.arguments.at(1)));
    }
    // One sound from its arrival to its last stop, though it drives there in two moves.
    REQUIRE(sirens.size() == 2);
    CHECK(sirens[0] == std::pair<std::int64_t, bool>(1000, true));
    CHECK(!sirens[1].second);
    const std::string stopped = std::to_string(sirens[1].first / 1000) + "." + std::to_string(1000 + sirens[1].first % 1000).substr(1);
    CHECK(with_word(world.trace, stopped + " finish #802 'PUMPER' action 2 move").size() == 1);
}

TEST_CASE("In freeplay a called unit comes at once, and the base holds only so many of a vehicle") {
    const Root root("openem4-game-dispatch-freeplay");
    prepare_dispatch(root);
    game::Session session({root.path}, depot(), "mod:Maps/yard.e4m");
    const game::World& world = session.world();
    REQUIRE(std::ranges::contains(world.trace, std::string("0.000 freeplay: money 5000")));
    session.call("PUMPER", 500, 0, 1000);
    session.call("PUMPER", 500, 0, 1000);
    session.run_until(1000);
    CHECK(std::ranges::contains(world.trace, std::string("1.000 call 2 'PUMPER' refused: the base holds 1 and 1 are out")));
    CHECK(std::ranges::contains(world.trace, std::string("1.000 call 1 'PUMPER' arrives")));
    CHECK(world.money == 4020);
}

TEST_CASE("Scripts read and move the camera, a cutscene holds the player's view, and the player jumps to the entry point") {
    const Root root("openem4-game-camera");
    prepare_dispatch(root);
    // Written for this test: a mission that reads the camera and a camera location, starts a
    // cutscene with a transition to that location and goes back when it ends, then takes the
    // player's freedom to move the camera and gives the entry point back.
    root.write("Game/Mission/scene.script", R"(
float gY;
float gRoll;
float gPitch;
float gYaw;
float gTowerX;
float gTowerYaw;
float gMidX;
bool gRunning;
int gFinished;
int gJumped;
object Scene : MissionScript
{
	void Start()
	{
		Vector eye = Camera::Get();
		gY = eye.y;
		float roll; float pitch; float yaw;
		Camera::GetRotation(roll, pitch, yaw);
		gRoll = roll; gPitch = pitch; gYaw = yaw;
		Vector at;
		Camera::GetTransition("tower", at, yaw, pitch, roll);
		gTowerX = at.x; gTowerYaw = yaw;
		Mission::StartCutScene();
		Mission::ShowBlackBars();
		Camera::StartTransition("TOWER", 2.f);
		Mission::StartSingleTimer("Mid", 1.f);
		Mission::StartSingleTimer("Lock", 6.f);
		Mission::StartSingleTimer("Open", 7.f);
	}
	void OnTimer(const char *timer, float time)
	{
		if (timer == "Mid") { Vector eye = Camera::Get(); gMidX = eye.x; gRunning = Mission::IsCutSceneRunning(); }
		if (timer == "Lock") Camera::DisableCameraXYMovement();
		if (timer == "Open") Camera::EnableEntryPoint();
	}
	void OnCameraTransitionFinished()
	{
		gFinished = gFinished + 1;
		if (gFinished == 1) { Mission::HideBlackBars(); Mission::EndCutScene(true, 1.f); }
	}
	void OnJumpToEntryPoint() { gJumped = gJumped + 1; }
};
)");
    root.write("Game/Command/camera.script", R"(
object Swing : CommandScript
{
	Swing() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Mission::StartCutScene();
		Mission::CloseBlackBars(0.f, 2.f);
		Camera::DisableCameraRotation();
		Camera::StartTransition("tower", 1.f);
		Camera::SetCameraToLocation("tower");
		Missing();
	}
};
object Lost : CommandScript { Lost() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Camera::StartTransition("nowhere", 1.f); } };
)");
    content::E4mMap map = depot();
    map.start_view = {"", {0, -1000, 1218}, 90, 45, 0};
    map.cameras = {{"tower", {1000, 0, 218}, 180, 60, 0}};
    game::Session session({root.path}, map, "mod:Maps/depot.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/scene.script");
    const game::World& world = session.world();
    const auto hex = [](float value) { char text[16]; std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(std::bit_cast<std::uint32_t>(value))); return std::string(text); };
    const auto camera_lines = [&] {
        std::vector<std::string> lines;
        for (const std::string& line : world.trace) {
            for (const std::string_view word : {"camera ", "the camera", "cutscene", "black bars", "view", "jump", "enter Scene::OnCamera", "enter Scene::OnJump"}) {
                if (line.find(word) != std::string::npos) { lines.push_back(line); break; }
            }
        }
        return lines;
    };

    // The player's view waits for the cutscene and for the transition back that ends it.
    session.set_camera({.eye = {100, 200, 1218}, .yaw = 0, .pitch = 30}, 500);
    session.set_camera({.eye = {100, 200, 1218}, .yaw = 0, .pitch = 30}, 2500);
    session.set_camera({.eye = {100, 200, 1218}, .yaw = 90, .pitch = 45}, 4000);
    session.jump_to_entry(4500);
    session.call("pumper", 500, 0, 5000);
    session.jump_to_entry(5500);
    session.jump_to_entry(6500);
    session.jump_to_entry(7500);

    // Where the map starts the view, and the location the mission names without its case.
    session.run_until(1000);
    std::string capture = session.capture();
    CHECK(global(capture, "gY") == "gY = float " + hex(-1000));
    CHECK(global(capture, "gRoll") == "gRoll = float " + hex(0));
    CHECK(global(capture, "gPitch") == "gPitch = float " + hex(45));
    CHECK(global(capture, "gYaw") == "gYaw = float " + hex(90));
    CHECK(global(capture, "gTowerX") == "gTowerX = float " + hex(1000));
    CHECK(global(capture, "gTowerYaw") == "gTowerYaw = float " + hex(180));
    // Halfway through a transition that stops smoothly, the eye has come three quarters of the way.
    CHECK(global(capture, "gMidX") == "gMidX = float " + hex(750));
    CHECK(global(capture, "gRunning") == "gRunning = true");
    CHECK(capture.find("\ncutscene running\ncamera at ") != std::string::npos);
    CHECK(capture.find("\ncamera transition 0 until 2000 smooth stop\n") != std::string::npos);
    CHECK(capture.find("\ncamera bars shown since 0 over " + hex(3) + " black " + hex(0) + "\ncamera player moves zooms rotates\n") != std::string::npos);

    session.run_until(8000);
    CHECK(camera_lines() == std::vector<std::string>{
                "0.000 cutscene starts",
                "0.000 black bars shown over 3.000 s",
                "0.000 camera transition to 'TOWER' over 2.000 s",
                "0.500 the player's view refused: a cutscene runs",
                "2.050 camera transition ended",
                "2.050 enter Scene::OnCameraTransitionFinished() [load 2]",
                "2.050 black bars hidden over 3.000 s",
                "2.050 cutscene ends",
                "2.050 camera transition back over 1.000 s",
                "2.500 the player's view refused: a camera transition runs",
                "3.100 camera transition ended",
                "3.100 enter Scene::OnCameraTransitionFinished() [load 2]",
                "4.000 the player's view from (100.00, 200.00, 1218.00), yaw 90.000, pitch 45.000",
                "4.500 the jump to the entry point refused: no unit has been called",
                // To look at the call's target from the view's height and angles.
                "5.500 the jump to the entry point of call 1: the view from (500.00, -2000.00, 1218.00)",
                "5.500 enter Scene::OnJumpToEntryPoint() [load 2]",
                "6.000 the player may not move the camera",
                "6.500 the jump to the entry point refused: the player may not move the camera",
                "7.000 the player may jump to the entry point",
                "7.500 the jump to the entry point of call 1: the view from (500.00, -2000.00, 1218.00)",
                "7.500 enter Scene::OnJumpToEntryPoint() [load 2]",
            });
    capture = session.capture();
    CHECK(global(capture, "gFinished") == "gFinished = int 2");
    CHECK(global(capture, "gJumped") == "gJumped = int 2");
    CHECK(capture.find("\ncamera bars hidden since 2050 over " + hex(3) + " black " + hex(0) + "\ncamera player zooms rotates entry point\n") != std::string::npos);

    // A failed callback keeps what it did to the camera.
    std::size_t start = world.trace.size();
    issue_now(session, "Swing", "clerk", 0, 0);
    CHECK(std::ranges::contains(lines_from(world, start, false), std::string("black bars closed over 3.000 s, black for 2.000 s")));
    CHECK(session.capture().find("\ncamera bars closed since ") != std::string::npos);
    start = world.trace.size();
    issue_now(session, "Lost", "clerk", 0, 0);
    CHECK(std::ranges::any_of(lines_from(world, start, false), [](const std::string& line) { return line.ends_with(": no camera location is named 'nowhere' in 'Camera::StartTransition'"); }));

    // Orders not yet due are kept.
    session.set_camera({.eye = {0, 0, 1218}, .yaw = 90, .pitch = 45}, 9000);
    session.jump_to_entry(9500);
    capture = session.capture();
    CHECK(capture.find("\npending 9000 view at ") != std::string::npos);
    CHECK(capture.find("\npending 9500 jump to the entry point\n") != std::string::npos);
}

TEST_CASE("Scripts create vehicles and persons, place them, charge for them and select them, and a failed callback keeps all it did") {
    const Root root("openem4-game-buying");
    prepare_dispatch(root);
    root.write("Game/Command/buying.script", buying_orders);
    game::Session session({root.path}, depot(), "mod:Maps/depot.e4m");
    session.load_commands();
    const game::World& world = session.world();
    const std::size_t start = world.trace.size();
    issue_now(session, "Buy", "clerk", 0, 0);
    REQUIRE(world.money == 1500);
    // Each is made where the original makes one (inventory section 8), and moved from there.
    CHECK(with_word(lines_from(world, start, false), " at (-65500.00, 65500.00, -65500.00)") == std::vector<std::string>{
              "create #802 'bought' from mod:Prototypes/pumper.e4p at (-65500.00, 65500.00, -65500.00)",
              "create #803 'crew' from mod:Prototypes/hoseman.e4p at (-65500.00, 65500.00, -65500.00)",
          });
    CHECK(position(session, "bought") == game::Vec3{100, 100, -782});
    CHECK(position(session, "crew") == game::Vec3{100, 100, -782});
    CHECK(world.selection == std::vector<game::Entity>{session.find_object("bought")});
    issue_now(session, "BuyBadly", "clerk", 0, 0);
    CHECK(world.money == 0);
    const std::string capture = session.capture();
    CHECK(capture.find("vehicle #804 'bought' ") != std::string::npos);
    CHECK(capture.find("person #805 'crew' ") != std::string::npos);
    CHECK(world.selection.size() == 2);
}

namespace {
constexpr std::string_view leaving_mission = R"(
int gLeft;
int gLastLeft;
object Leaving : MissionScript
{
	void OnMissionLeft(GameObject *o) { gLeft = gLeft + 1; gLastLeft = o->GetID(); }
};
)";
constexpr std::string_view unloading_orders = R"(
object Out : CommandScript
{
	Out() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Caller);
		PersonList seated = v.GetPassengers();
		seated.GetPerson(0)->PushActionLeaveCar(ACTION_NEWLIST, Caller);
	}
};
)";
}

TEST_CASE("A unit sent home drives to its exit and leaves with its occupants, refunding nothing, and each kind of cancellation changes state and money as stated") {
    const Root root("openem4-game-return");
    prepare_dispatch(root);
    root.write("Game/Mission/leaving.script", leaving_mission);
    root.write("Game/Command/unloading.script", unloading_orders);
    const auto run = [&](jobs::Scheduler* scheduler) {
        game::Session session({root.path}, depot(), "mod:Maps/depot.e4m", scheduler);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/leaving.script");
        session.call("PUMPER", 500, 0, 1000);
        session.call("CAB", 0, 300, 1000);
        session.cancel_call(2, 3000);  // On its way: refunded.
        session.call("CAB", 0, 300, 4000);
        session.cancel_call(3, 2000);  // Before it is made: nothing charged.
        session.cancel_call(1, 8000);  // On the map: refused.
        session.cancel("PUMPER", 8000);  // Its drive cleared half-way.
        session.move("PUMPER", 500, 0, 9000);
        session.issue("Out", "PUMPER", "PUMPER", 14000);  // One hoseman gets out and stays.
        session.select({"PUMPER"}, 14500);
        session.send_home("selection", 15000);
        session.move("PUMPER", 1000, 500, 16000);  // The return interrupted.
        session.send_home("PUMPER", 17000);
        std::vector<std::string> captures;
        for (const std::int64_t until : {std::int64_t{3000}, std::int64_t{8000}, std::int64_t{16000}, std::int64_t{30000}}) {
            session.run_until(until);
            captures.push_back(session.capture());
        }
        return std::tuple(session.world().trace, captures, session.world().money, session.failed());
    };
    const auto reference = run(nullptr);
    const std::vector<std::string>& trace = std::get<0>(reference);
    const std::vector<std::string>& captures = std::get<1>(reference);
    REQUIRE_FALSE(std::get<3>(reference));
    const auto has = [&](std::string_view line) { return std::ranges::contains(trace, std::string(line)); };
    // Each stage and what it cost.
    CHECK(with_word(trace, " money ") == std::vector<std::string>{
                "0.000 campaign mission 3: money 2000",
                "1.000 money 2000 -> 1020: call 1 'PUMPER', vehicle 900, crew 80",
                "1.000 money 1020 -> 720: call 2 'CAB', vehicle 300, crew 0",
                "3.000 money 720 -> 1020: cancel call 2 'CAB': on its way, refunded 300",
            });
    CHECK(has("2.000 cancel call 3 'CAB': not made, nothing charged"));
    CHECK_FALSE(has("4.000 call 3 'CAB' to (0.00, 300.00, -782.00)"));
    CHECK_FALSE(has("6.000 call 2 'CAB' arrives"));
    CHECK(has("8.000 cancel call 1 'PUMPER' refused: its unit is on the map; send it home"));
    CHECK(has("8.000 cancel the orders of #802 'PUMPER'"));
    CHECK(with_word(trace, "8.000 remove #802").size() == 1);
    CHECK(has("15.000 send #802 'PUMPER' home"));
    CHECK(has("16.000 remove #802 'PUMPER' action 5 move: aborted at (690.00, 0.00, -782.00)"));
    CHECK(has("17.000 send #802 'PUMPER' home"));
    CHECK(with_word(trace, "leave map").size() == 1);
    CHECK(with_word(trace, "leave map")[0].ends_with("leave map #802 'PUMPER' at (3000.00, 0.00, -782.00), occupants 1"));
    // The vehicle and the hoseman inside are reported leaving; the one outside stays. The mission
    // defines no callback this world does not call.
    CHECK(with_word(trace, "not called by this world").empty());
    CHECK(global(captures.back(), "gLeft") == "gLeft = int 2");
    CHECK(global(captures.back(), "gLastLeft") == "gLastLeft = int 802");
    CHECK(captures.back().find("'HOSEMAN' 'mod:Prototypes/hoseman.e4p'") != std::string::npos);
    CHECK(captures.back().find("\ncall 1 'PUMPER' arrived to 43fa0000 00000000 c4438000 charged 980 arrives 5000 vehicle deleted\n") != std::string::npos);
    CHECK(captures.back().find("\ncall 2 'CAB' cancelled ") != std::string::npos);
    CHECK(std::get<2>(reference) == 1020);
    // The same trace and captures on any number of workers.
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, cores}) {
        jobs::Scheduler scheduler(workers);
        INFO(workers << " workers");
        CHECK(run(&scheduler) == reference);
    }
}

TEST_CASE("A vehicle with no exit for its kind fails its return and stays, and in freeplay one that left frees its place at the base") {
    const Root root("openem4-game-return-freeplay");
    prepare_dispatch(root);
    content::E4mMap closed = depot();
    closed.entries_and_exits.pop_back();
    game::Session session({root.path}, closed, "mod:Maps/yard.e4m");
    session.call("PUMPER", 500, 0, 1000);
    session.send_home("PUMPER", 2000);
    session.run_until(2050);
    CHECK(session.world().trace.back() == "2.050 fail #802 'PUMPER' action 3 move: the map has no exit for ground vehicles of type 8");
    // The tutorial's exit, saved without the type it is for, takes any.
    content::E4mMap unwritten = depot();
    unwritten.entries_and_exits.back().vehicle_type = 0xBAADF00D;
    session.load_world({root.path}, unwritten, "mod:Maps/yard.e4m");
    session.call("PUMPER", 500, 0, 1000);
    session.send_home("PUMPER", 2000);
    session.run_until(20000);
    CHECK(with_word(session.world().trace, "delete #802 'PUMPER'").size() == 1);
    session.load_world({root.path}, depot(), "mod:Maps/yard.e4m");
    session.call("PUMPER", 500, 0, 1000);
    session.send_home("PUMPER", 2000);
    session.call("PUMPER", 500, 0, 20000);
    session.run_until(20000);
    const game::World& world = session.world();
    CHECK(std::ranges::contains(world.trace, std::string("20.000 call 2 'PUMPER' arrives")));
    CHECK(world.money == 5000 - 2 * 980);
}

TEST_CASE("Person and Vehicle wrap only objects of their class, casts check the class, and a handle kept past a delete fails") {
    const Root root("openem4-game-wrappers");
    prepare_car_park(root);
    game::Session session({root.path}, car_park(), "car park");
    session.load_commands();
    issue_now(session, "Wrap", "driver", "van");
    REQUIRE_FALSE(session.failed());
    const std::string capture = session.capture();
    // A Person of a vehicle is null; a Vehicle of it and a GameObject of a person are not.
    CHECK(global(capture, "gPersonOfVehicle") == "gPersonOfVehicle = false");
    CHECK(global(capture, "gVehicleOfVehicle") == "gVehicleOfVehicle = true");
    CHECK(global(capture, "gObjectOfPerson") == "gObjectOfPerson = true");
    CHECK(global(capture, "gID") == "gID = int 704");
    CHECK(global(capture, "gType") == "gType = int 17");
    // The GameObject cast back to a Person reads the prototype's Role.
    CHECK(global(capture, "gRole") == "gRole = int 2");
    CHECK(global(capture, "gKept") == "gKept = GameObject spawn 4");

    // A cast to a class the object is not of fails the callback.
    std::size_t before = session.world().trace.size();
    issue_now(session, "BadCast", "driver", "van");
    std::vector<std::string> lines = lines_from(session.world(), before, false);
    REQUIRE(with_word(lines, ": a Person is not a Vehicle").size() == 1);

    // Kept past the van's deletion, the handle fails before any host function sees it.
    issue_now(session, "Scrap", "driver", "van");
    before = session.world().trace.size();
    issue_now(session, "UseKept", "driver", 0, 0);
    lines = lines_from(session.world(), before, false);
    REQUIRE(lines.size() >= 3);
    CHECK(with_word(lines, ": a Vehicle handle (slot ").size() == 1);
    CHECK(with_word(lines, ") no longer names an object").size() == 1);
    CHECK(global(session.capture(), "gKept") == "gKept = GameObject stale");
}

TEST_CASE("A person walks to a vehicle's door, turns, gets in, rides with it and gets out beside the door, and the capture holds who sits where") {
    const Root root("openem4-game-cabin");
    prepare_car_park(root);
    game::Session session({root.path}, car_park(), "car park");
    session.load_commands();
    game::World& world = session.world();
    session.issue("Board", "driver", "van", 1000);
    session.issue("Board", "mate", "van", 1000);
    session.run_until(12000);
    REQUIRE_FALSE(session.failed());
    // Both make for the passenger door, 40 units out from the van's left side.
    CHECK(cabin_lines(world) == std::vector<std::string>{
                "6.800 turn #701 'driver' to face #704 'van': (-0.514, 0.857)",
                "6.800 turn #702 'mate' to face #704 'van': (-0.514, 0.857)",
                "7.400 enter #701 'driver' into #704 'van' (action 3): passenger 1 of 2",
                "7.400 enter #702 'mate' into #704 'van' (action 6): passenger 2 of 2",
            });
    CHECK(global(session.capture(), "gFree") == "gFree = int 2");
    CHECK(global(session.capture(), "gCar") == "gCar = int -1");
    std::string capture = session.capture();
    CHECK(capture.find("entity 1 person #701 'driver' 'mod:Prototypes/driver.e4p' at 43fa0000 00000000 c4438000 selectable role 2 facing bf03b5fe 3f5b84a8 inside 4 passenger") != std::string::npos);
    CHECK(capture.find(" inside 4 passenger commands") != std::string::npos);
    CHECK(capture.find("  occupants passengers 1 2 transports\n") != std::string::npos);

    // Board is offered no more: the van is full.
    issue_now(session, "Board", "third", "van");
    CHECK(global(session.capture(), "gFree") == "gFree = int 0");

    // They ride with the van, and get out in the order they got in beside the passenger door.
    session.issue("Drive", "van", 0, 0, 12000);
    session.run_until(17000);
    CHECK(position(session, "driver") == game::Vec3{2000, 0, -782});
    CHECK(position(session, "mate") == game::Vec3{2000, 0, -782});
    std::size_t before = world.trace.size();
    session.issue("Unload", "van", "van", 17000);
    session.run_until(19000);
    CHECK(cabin_lines(world, before) == std::vector<std::string>{
                "17.600 leave #701 'driver' from #704 'van' (action 8) at (2060.00, -100.00, -782.00)",
                "17.600 leave #702 'mate' from #704 'van' (action 9) at (2060.00, -100.00, -782.00)",
            });
    capture = session.capture();
    CHECK(capture.find("occupants") == std::string::npos);
    CHECK(capture.find(" inside ") == std::string::npos);
}

TEST_CASE("Each person who gets out stands clear of those who got out before it") {
    const Root root("openem4-game-get-out");
    prepare_car_park(root);
    // A path gives the map navigation, and so persons and vehicles bodies.
    content::E4mMap map = car_park();
    content::E4mPath road{};
    road.name = "Road";
    road.points = {{3000, 3000, -782}, {4000, 3000, -782}};
    road.lane_offsets = {100};
    road.speed = 8;
    map.paths = {road};
    game::Session session({root.path}, map, "car park");
    game::World& world = session.world();
    const game::Entity van = session.find_object("van");
    const std::vector<game::Entity> crew{session.find_object("driver"), session.find_object("mate"), session.find_object("third")};
    game::set_seats(world, van, false, 3);
    for (const game::Entity person : crew) game::seat(world, person, van, false, "test");
    for (const game::Entity person : crew) game::unseat(world, person, "test");
    CHECK(position(session, "driver") == game::Vec3{560, -100, -782});
    for (std::size_t i = 0; i < crew.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            const game::Vec3 a = world.registry.get<game::Position>(crew[i]).value, b = world.registry.get<game::Position>(crew[j]).value;
            // Two cylinders of radius 20, and room to get past.
            CHECK(std::hypot(a[0] - b[0], a[1] - b[1]) >= 45);
        }
    }
}

TEST_CASE("Getting in is refused for a full vehicle, a moving one, one too far away, and a person ordered elsewhere half-way never gets in") {
    const Root root("openem4-game-refusals");
    prepare_car_park(root);
    game::Session session({root.path}, car_park(), "car park");
    session.load_commands();
    game::World& world = session.world();

    SECTION("full") {
        // The car has one seat and no doors: a person gets in from beside its left side.
        session.issue("Board", "driver", "car", 0);
        session.issue("Board", "third", "car", 0);
        session.run_until(15000);
        CHECK(cabin_lines(world) == std::vector<std::string>{
                    "10.200 turn #701 'driver' to face #705 'car': (0.000, 1.000)",
                    "10.600 turn #703 'third' to face #705 'car': (0.000, 1.000)",
                    "10.800 enter #701 'driver' into #705 'car' (action 3): passenger 1 of 1",
                    "10.800 enter #703 'third' stops: #705 'car' has no free passenger seat (1 of 1 taken)",
                });
    }
    SECTION("moving") {
        session.issue("Board", "driver", "van", 0);
        session.issue("Drive", "van", 0, 0, 5000);
        session.run_until(12000);
        // It walked to where the door was when it set off; the van left meanwhile.
        CHECK(cabin_lines(world) == std::vector<std::string>{
                    "5.800 turn #701 'driver' to face #704 'van': (0.514, 0.857)",
                    "5.850 enter #701 'driver' refused: #704 'van' is moving",
                });
    }
    SECTION("too far") {
        session.issue("Climb", "driver", "van", 0);
        session.run_until(100);
        CHECK(cabin_lines(world) == std::vector<std::string>{"0.050 enter #701 'driver' refused: #701 'driver' stands farther than 200 from every door of #704 'van'"});
    }
    SECTION("interrupted on the way") {
        session.issue("Board", "driver", "van", 0);
        session.issue("Drive", "driver", 0, 0, 3000);
        session.run_until(12000);
        CHECK(cabin_lines(world).empty());
        CHECK(std::ranges::find(world.trace, "3.000 remove #701 'driver' action 2 turn: never started") != world.trace.end());
        CHECK(std::ranges::find(world.trace, "3.000 remove #701 'driver' action 3 enter: never started") != world.trace.end());
        CHECK_FALSE(world.registry.all_of<game::Inside>(session.find_object("driver")));
    }
    REQUIRE_FALSE(session.failed());
}

TEST_CASE("Deleting a vehicle deletes its occupants, deleting an occupant frees its seat, and a failed callback keeps the seat it gave") {
    const Root root("openem4-game-occupants");
    prepare_car_park(root);
    game::Session session({root.path}, car_park(), "car park");
    session.load_commands();
    game::World& world = session.world();
    issue_now(session, "Seat", "driver", "van");
    issue_now(session, "Seat", "mate", "van");
    CHECK(global(session.capture(), "gCar") == "gCar = int 704");
    CHECK(position(session, "mate") == game::Vec3{500, 0, -782});

    SECTION("an occupant deleted") {
        std::size_t before = world.trace.size();
        issue_now(session, "Scrap", "third", "driver");
        CHECK(cabin_lines(world, before) == std::vector<std::string>{"0.000 delete #701 'driver'", "0.000 unseat #701 'driver' from #704 'van': deleted"});
        CHECK(session.capture().find("  occupants passengers 2 transports\n") != std::string::npos);
        // Its seat is free again.
        issue_now(session, "Seat", "third", "van");
        CHECK(session.capture().find("  occupants passengers 2 3 transports\n") != std::string::npos);
    }
    SECTION("the vehicle deleted by a script") {
        std::size_t before = world.trace.size();
        issue_now(session, "Scrap", "third", "van");
        CHECK(cabin_lines(world, before) == std::vector<std::string>{
                    "0.000 delete #704 'van'",
                    "0.000 delete #701 'driver'",
                    "0.000 unseat #701 'driver' from #704 'van': deleted",
                    "0.000 delete #702 'mate'",
                    "0.000 unseat #702 'mate' from #704 'van': deleted",
                });
        CHECK_THROWS(session.find_object("mate"));
    }
    SECTION("the vehicle leaving the map") {
        std::size_t before = world.trace.size();
        issue_now(session, "Away", "van", 0, 0);
        session.run_until(50);
        CHECK(cabin_lines(world, before) == std::vector<std::string>{
                    "0.050 delete #704 'van'",
                    "0.050 delete #701 'driver'",
                    "0.050 unseat #701 'driver' from #704 'van': deleted",
                    "0.050 delete #702 'mate'",
                    "0.050 unseat #702 'mate' from #704 'van': deleted",
                });
    }
    SECTION("a full vehicle fails AddPassenger, and a failed callback that seated a person leaves it seated") {
        std::size_t before = world.trace.size();
        issue_now(session, "Seat", "third", "van");
        std::vector<std::string> lines = lines_from(world, before, false);
        CHECK(with_word(lines, ": #704 'van' has no free passenger seat (2 of 2 taken)").size() == 1);
        before = world.trace.size();
        issue_now(session, "SeatBadly", "third", "van");
        lines = lines_from(world, before, false);
        CHECK(std::ranges::contains(lines, std::string("enter #703 'third' into #704 'van' (AddPassenger): passenger 3 of 3")));
        CHECK(world.registry.get<game::Inside>(session.find_object("third")).vehicle == session.find_object("van"));
    }
    REQUIRE(world.registry.storage<game::Inside>().size() <= 3);
}

TEST_CASE("A person in a vehicle is in no trigger and in no mover's way, and the same orders give the same trace and captures on any number of workers") {
    using std::chrono::nanoseconds;
    const Root root("openem4-game-cabin-workers");
    prepare_walking(root);
    prepare_car_park(root);
    content::E4mMap map = walking_map({placed(8, 704, "van", {500, 0, -782})});
    map.objects[0].commands = {"Board", "Seat", "Walk"};
    map.objects[1].commands = {"Walk"};
    map.objects[2].commands = {"Unload", "Drive", "Walk"};
    put(root, "Prototypes/walker.e4p", unit_file("mod:Prototypes/walker.e4p", {{"Role", 1}, {"TerrainClass", 9}}));
    // A trigger round the van and the place it drives to.
    content::E4mTrigger yard_trigger{};
    yard_trigger.name = "yard";
    yard_trigger.points = {{300, -300, -782}, {2300, -300, -782}, {2300, 300, -782}, {300, 300, -782}};
    yard_trigger.closed = true;
    map.triggers = {yard_trigger};
    const auto run = [&](const std::function<void(game::Session&, std::int64_t)>& drive, jobs::Scheduler* scheduler) {
        game::Session session({root.path}, map, "cabin", scheduler);
        session.load_commands();
        session.issue("Board", "walker", "van", 100);
        // The guard walks to where the walker stood at the door, where its body stays.
        session.issue("Walk", "guard", 560, -80, 9000);
        session.issue("Drive", "van", 0, 0, 16000);
        session.issue("Unload", "van", "van", 24000);
        std::vector<std::string> captures;
        drive(session, 10000);
        captures.push_back(session.capture());
        drive(session, 26000);
        captures.push_back(session.capture());
        return std::pair(session.world().trace, captures);
    };
    const auto unframed = [](game::Session& session, std::int64_t until) { session.run_until(until); };
    const auto irregular = [](game::Session& session, std::int64_t until) {
        std::uint64_t seed = 5;
        for (int frame = 1; session.world().now_ms < until; ++frame) {
            session.frame(frame % 40 == 0 ? nanoseconds(1'500'000'000) : nanoseconds(100'000 + mix(seed) % 120'000'000), until);
        }
    };
    const auto reference = run(unframed, nullptr);
    const std::vector<std::string>& trace = reference.first;
    // In the yard trigger it leaves once inside and enters again once out, each found by the
    // next tick's check. Walking in, it is inside once its circle of radius 35 overlaps the edge.
    CHECK(with_word(trace, "trigger 'yard': #601") == std::vector<std::string>{
                "2.900 trigger 'yard': #601 'walker' entered",
                "6.550 trigger 'yard': #601 'walker' left",
                "24.650 trigger 'yard': #601 'walker' entered",
            });
    CHECK(with_word(trace, " enter #601") == std::vector<std::string>{"6.500 enter #601 'walker' into #704 'van' (action 3): passenger 1 of 2"});
    // It rode to the van's new place and got out beside its door there.
    CHECK(with_word(trace, " leave #601").size() == 1);
    CHECK(with_word(trace, " leave #601")[0].starts_with("24.600 leave #601 'walker' from #704 'van' (action "));
    // The guard is held by nobody: the walker's body stays where it got in, met by no mover.
    CHECK(with_word(trace, " halt #602").empty());
    CHECK(reference.second[0].find(" inside 3 passenger") != std::string::npos);
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, cores}) {
        jobs::Scheduler scheduler(workers);
        INFO(workers << " workers");
        CHECK(run(unframed, &scheduler) == reference);
        CHECK(run(irregular, &scheduler) == reference);
    }
}

TEST_CASE("A person walking to a vehicle's door is not held by that vehicle when its way runs through it") {
    const Root root("openem4-game-door-way");
    prepare_walking(root);
    prepare_car_park(root);
    content::E4mMap map = walking_map({placed(8, 704, "van", {500, 0, -782})});
    // North of the van, whose passenger door is on its south side: the straight way to the door
    // passes 50 units from the van's origin, inside its cylinder and the walker's radius.
    map.objects[0].position = {500, 400, -782};
    map.objects[0].commands = {"Board"};
    put(root, "Prototypes/walker.e4p", unit_file("mod:Prototypes/walker.e4p", {{"Role", 1}, {"TerrainClass", 9}}));
    game::Session session({root.path}, map, "door", nullptr);
    session.load_commands();
    session.issue("Board", "walker", "van", 100);
    session.run_until(12000);
    const game::World& world = session.world();
    CHECK(contact_lines(world).empty());
    CHECK(with_word(world.trace, " enter #601") == std::vector<std::string>{"5.900 enter #601 'walker' into #704 'van' (action 3): passenger 1 of 2"});
}

namespace {
// The trace from the first order or the mission's constructor on.
std::vector<std::string> scenario_lines(const game::World& world) {
    std::vector<std::string> lines;
    const std::vector<std::string> contact = contact_lines(world);
    for (const std::string& line : world.trace) {
        if (lines.empty() && line.find(" issue ") == std::string::npos && line.find(" enter Mission01::Mission01()") == std::string::npos) continue;
        // Persons walking their paths meet one another; the scripts' scenarios do not look at that.
        if (std::ranges::find(contact, line) != contact.end()) continue;
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> containing(const std::vector<std::string>& lines, std::initializer_list<std::string_view> words) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (std::ranges::any_of(words, [&](std::string_view word) { return line.find(word) != std::string::npos; })) kept.push_back(line);
    }
    return kept;
}

content::E4mMap mission_01(const std::vector<std::filesystem::path>& roots) {
    return content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/m01.e4m")));
}
}

// Needs a lawful installation with Los Angeles Mod v2.1. Set OPENEM4_GAME_DATA to the Data
// directory and OPENEM4_LA_MOD to the mod directory to run it.
TEST_CASE("Installed MoveTo walks a mission 01 worker, a second order replaces the first, and LA's MoveTo runs in place of Data's") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const std::filesystem::path data = data_directory, mod = mod_directory;

    // The same orders with Data alone and with LA Mod first: walk, then a new point at 3 s.
    const auto run = [](const std::vector<std::filesystem::path>& roots) {
        auto session = std::make_unique<game::Session>(roots, mission_01(roots), "mod:Maps/m01.e4m");
        session->load_commands();
        session->run_until(1000);
        session->issue("MoveTo", "worker01", -1100, 1000);
        session->run_until(3000);
        session->issue("MoveTo", "worker01", -1500, 800);
        session->run_until(10000);
        return session;
    };
    // The orders' lines but the idle waits of the other persons.
    const auto movement = [](const std::vector<std::string>& lines) {
        std::vector<std::string> kept = containing(lines, {" push ", " remove ", " start ", " finish "});
        std::erase_if(kept, [](const std::string& line) { return line.find("#1711 ") == std::string::npos || line.find(" wait") != std::string::npos; });
        for (std::string& line : kept) {
            const std::size_t at = line.find(" action ") + 8;
            line.replace(at, line.find(' ', at) - at, "n");
            if (const std::size_t queue = line.find(" newlist queue "); queue != std::string::npos) line.resize(queue);
        }
        return kept;
    };
    const std::vector<std::string> moved{
        "1.000 push #1711 'worker01' action n move to (-1100.00, 1000.00, -782.00) flag true",
        "1.050 start #1711 'worker01' action n move from (-1500.99, 1259.85, -782.00) to (-1100.00, 1000.00, -782.00)",
        "3.000 push #1711 'worker01' action n move to (-1500.00, 800.00, -782.00) flag true",
        "3.000 remove #1711 'worker01' action n move: aborted at (-1337.35, 1153.81, -782.00)",
        "3.050 start #1711 'worker01' action n move from (-1337.35, 1153.81, -782.00) to (-1500.00, 800.00, -782.00)",
        "6.950 finish #1711 'worker01' action n move at (-1500.00, 800.00, -782.00)",
    };

    const std::unique_ptr<game::Session> base = run({data});
    const std::vector<std::string> base_lines = scenario_lines(base->world());
    REQUIRE(base_lines[0].starts_with("1.000 issue MoveTo [load 65 mod:Scripts/Game/Command/move.script from root 0] to #1711 'worker01'"));
    REQUIRE(containing(base_lines, {" enter "}).size() == 4);
    REQUIRE(containing(base_lines, {" enter MoveTo::CheckTarget(", " enter MoveTo::PushActions("}).size() == 4);
    REQUIRE(movement(base_lines) == moved);
    REQUIRE_FALSE(base->failed());

    const std::unique_ptr<game::Session> la = run({mod, data});
    const std::vector<std::string> la_lines = scenario_lines(la->world());
    REQUIRE(la_lines[0].starts_with("1.000 issue MoveTo [load 84 mod:Scripts/Game/Command/move.script from root 0] to #1711 'worker01'"));
    // LA's file was read again for Data's name; the first load keeps the name.
    REQUIRE(std::ranges::count(la->world().trace, std::string("0.000 duplicate MoveTo [load 167]: MoveTo [load 84] keeps the name")) == 1);
    REQUIRE(la->loads()[166].root == 0);
    // LA's MoveTo adds CheckPossible; the unit's movement is the same.
    REQUIRE(containing(la_lines, {" enter "}).size() == 6);
    REQUIRE(containing(la_lines, {" enter MoveTo::CheckPossible("}).size() == 2);
    REQUIRE(movement(la_lines) == moved);
    REQUIRE(la->executed().at("bool GameObject::HasCommand(const char*)") == 2);
    REQUIRE_FALSE(base->executed().contains("bool GameObject::HasCommand(const char*)"));
    REQUIRE_FALSE(la->failed());
}

TEST_CASE("Installed mission 01 constructs, its Start runs to the end, and Update and GetMissionState run on every tick") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.run_until(5000);
    const std::vector<std::string> lines = scenario_lines(session.world());
    REQUIRE(lines[0] == "0.000 enter Mission01::Mission01() [load 1]");
    REQUIRE(lines[1].starts_with("0.000 not called by this world: Mission01::SerializeTo, "));
    // Start makes no area lights, keeps the workers at their paths' ends and starts two timers.
    REQUIRE(std::vector(lines.begin() + 2, lines.begin() + 10) == std::vector<std::string>{
                "0.000 enter Mission01::Start() [load 1]",
                "0.000 present Game::CreateAreaLightsAroundTrigger('target_church', 'arealight', 400.000)",
                "0.000 path 'run_worker01' keeps what reaches its end",
                "0.000 path 'run_worker02' keeps what reaches its end",
                "0.000 timer start 'HelpRTW' single 1.000 s due 1.000",
                "0.000 timer start 'CutDownRain' interval 5.000 s due 5.000",
                "0.000 present Audio::PlaySoundtrack('1')",
                "0.000 return Mission01::Start",
            });
    // Update runs on every tick, GetMissionState then adds the objective the two injured persons
    // call for, and move_plank reports the injured person lying in it. The trace keeps each first
    // call, and the second GetMissionState, which no longer adds it.
    std::vector<std::string> ticks(lines.begin() + 10, lines.end());
    std::erase_if(ticks, [](const std::string& line) { return line.find("wait") != std::string::npos || line.find("Action") != std::string::npos; });
    REQUIRE(std::vector(ticks.begin(), ticks.begin() + 9) == std::vector<std::string>{
                "0.050 enter Mission01::Update() [load 1]",
                "0.050 return Mission01::Update",
                "0.050 enter Mission01::GetMissionState() [load 1]",
                "0.050 objective 'TRANSPORT_INJURED' \"Remove all victims!\" added, 'SUPERV_M01_OBJ03', 'SUPERV_OBJ_VICTIMS_TRANSPORTED'",
                "0.050 return Mission01::GetMissionState = 0",
                "0.050 enter Mission01::OnTrigger('move_plank', #1551 'Injured') [load 1]",
                "0.050 return Mission01::OnTrigger",
                "0.100 enter Mission01::GetMissionState() [load 1]",
                "0.100 return Mission01::GetMissionState = 0",
            });
    // GetMissionState asks its default logic once a tick.
    REQUIRE(session.executed().at("bool Mission::IsDefaultLogicNegative()") == 100);
    REQUIRE(session.world().timers.size() == 1);
    REQUIRE(session.outcome() == game::Outcome::running);
    REQUIRE_FALSE(session.failed());
}

// Needs a lawful installation, as above. The orders of mission01.hpp. The cutscene's Collapse timer
// lets both debris objects fall; they slide down the scaffold onto the burning barrel, whose push
// into the heap sets it burning, and the script injures worker02 as they strike him.
TEST_CASE("Installed mission 01 succeeds once its fire is out and its three victims have left in RTWs, and the campaign goes on to mission 2") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    order_mission_01(session);
    session.run_until(300000);
    const game::World& world = session.world();
    for (const std::string_view line : {
             "32.500 free #1551 'Injured' from under #79668 'Plank' (action 122)",
             "33.500 enter Mission01::OnPostAction('EActionPull', #96309 'FIREFIGHTER' action 122) [load 104]",
             "39.400 equip #96309 'FIREFIGHTER' with fire extinguisher (from #96308 'RW', action 135)",
             "53.550 cutscene starts",
             "54.550 unfreeze #49332 'Debris'",
             "54.550 unfreeze #49334 'Debris'",
             "57.300 enter Mission01::OnCollision(#49332 'Debris', #96307 'Barrel') [load 104]",
             "57.300 unfreeze #96307 'Barrel'",
             "57.300 ignite #70274 'Heap' fire 1807 (heapm01): Burn",
             "57.300 cutscene ends",
             "57.550 flee #1711 'worker01' along 'run_worker01' from (-1500.99, 1259.85, -782.00)",
             "57.600 injure #1550 'worker02' (Injure INJUREREASON_UNKNOWN, true), losing 1.50 life a second",
             "75.700 extinguish #70274 'Heap' fire 1807 (heapm01) by water, with 98.64% left to burn",
             "90.750 leave map #96313 'RTW' at (-6265.71, -114.98, -782.00), occupants 3",
             "96.650 leave map #96310 'RTW' at (-6265.71, -114.98, -782.00), occupants 3",
             "120.200 leave map #96316 'RTW' at (-6265.71, -114.98, -782.00), occupants 3",
         }) {
        INFO(line);
        CHECK(std::ranges::count(world.trace, line) == 1);
    }
    CHECK(with_word(world.trace, " error ").empty());
    // The 3,175 spent is over the table's budget min of 2,950; every other row rates 1.
    CHECK(lines_from(world, world.trace.size() - 9) ==
          std::vector<std::string>{
              "120.250 enter Mission01::GetMissionState() [load 104]",
              "120.250 objective 'TRANSPORT_INJURED' accomplished",
              "120.250 present Audio::SetMusicLevel(0.700)",
              "120.250 return Mission01::GetMissionState = 1",
              "120.250 mission succeeded at 120.250 s; no tick runs after it",
              "120.250 score: injuries 1.000 in 2..6 factor 25 rates 1.000, deaths 0.000 in 0..2 factor 35 rates 1.000, burnt houses 0.000 in 0..0 factor 0 rates 1.000, "
              "burnt vehicles 0.000 in 0..3 factor 10 rates 1.000, burnt objects 0.000 in 3..40 factor 15 rates 1.000, minutes 2.004 in 5..15 factor 10 rates 1.000, "
              "budget 3175.000 in 2950..7500 factor 5 rates 0.951",
              "120.250 score 99: efficiency 0.998, time 1.000, budget 0.951, things 1.000, persons 1.000",
              "120.250 enter Mission01::GetSuccessComment(efficiency 0.998) [load 104]",
              "120.250 return Mission01::GetSuccessComment = 'SUPERV_M01_RES01'",
          });
    CHECK(world.now_ms == 120250);
    CHECK(session.outcome() == game::Outcome::succeeded);
    CHECK(session.score() == 99);
    CHECK_FALSE(session.failed());

    // The campaign goes on to mission 2, with its own budget, and runs its Start.
    const std::optional<content::CampaignMission> next = session.next_mission();
    REQUIRE(next.has_value());
    CHECK((next->index == 2 && next->map == "mod:Maps/m02.e4m" && next->script == "mod:Scripts/Game/Mission/2.script"));
    CHECK(lines_from(world, world.trace.size() - 2) == std::vector<std::string>{
              "120.250 campaign: mission 2 follows mission 1, which scored 99",
              "120.250 campaign: the part of the campaign before mission 2 (Specs/campaign_params.xml) is not played",
          });
    session.load_world(roots, content::read_e4m(content::read_file(content::find_logical(roots, next->map))), next->map);
    session.load_commands();
    session.load_mission(next->script);
    CHECK(with_word(world.trace, "0.000 campaign mission 2: money 10000").size() == 1);
    CHECK(with_word(world.trace, "0.000 enter Mission2::Start() [load 104]").size() == 1);
    CHECK(with_word(world.trace, "0.000 return Mission2::Start").size() == 1);
    CHECK(session.outcome() == game::Outcome::running);
    CHECK(session.progress() == std::map<std::uint32_t, std::int32_t>{{1, 99}});
    CHECK_FALSE(session.failed());
}

// Needs a lawful installation, as above. Without orders the injured persons' lives run out, and the
// second death is one more than the mission allows.
TEST_CASE("Installed mission 01 fails once both injured persons have died untreated, and the campaign does not go on") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.run_until(900000);
    const game::World& world = session.world();
    CHECK(with_word(world.trace, "810.100 die #31142 'Injured2'").size() == 1);
    CHECK(with_word(world.trace, "860.100 die #1551 'Injured'").size() == 1);
    CHECK(lines_from(world, world.trace.size() - 10) == std::vector<std::string>{
              "860.150 enter Mission01::GetMissionState() [load 104]",
              "860.150 objective 'TRANSPORT_INJURED' accomplished",
              "860.150 present Audio::SetMusicLevel(0.600)",
              "860.150 return Mission01::GetMissionState = 2",
              "860.150 mission failed at 860.150 s; no tick runs after it",
              "860.150 enter Mission01::GetFailReason() [load 104]",
              "860.150 return Mission01::GetFailReason = 'TOO_MANY_DIED'",
              "860.150 fail reason 'TOO_MANY_DIED' \"Too many victims!\"",
              "860.150 enter Mission01::GetFailComment() [load 104]",
              "860.150 return Mission01::GetFailComment = 'SUPERV_M01_FAIL01'",
          });
    CHECK(session.outcome() == game::Outcome::failed);
    CHECK_FALSE(session.score().has_value());
    CHECK_FALSE(session.next_mission().has_value());
    CHECK(world.trace.back() == "860.150 campaign: mission 1 failed; its summary offers to repeat it or to leave for the main menu");
    CHECK(session.progress().empty());
    CHECK_FALSE(session.failed());
}

// Needs a lawful installation, as above. worker01 walks from outside both of the map's triggers
// into target_church and on into move_plank, with mission 01 loaded.
TEST_CASE("Installed MoveTo walks a mission 01 worker into both of the map's triggers, and OnTrigger runs to the end for a civilian") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    // The map sets the barrel burning (T08 item 4).
    for (const std::string_view line : {
             "0.000 ignite #96307 'Barrel' fire 3941 (Barrel2_M01): the map",
             "0.000 fire: 151 materials; 547 fire objects on 486 objects, 1 burning; 0 fire objects of the map",
             "0.000 following paths: persons 34, vehicles 1; naming a path the map lacks 0",
             "0.000 walkable ground: 949 boxes of 844 objects; persons 676 tiles, 2363 polygons; vehicles 324 tiles, 1678 polygons",
             "0.000 collision: bodies for 633 objects and 102 persons and vehicles, 151 shapes",
             "0.000 trigger 'target_church': 4 points, kinds 2, 0 inside",
             "0.000 trigger 'move_plank': 4 points, kinds 4, 1 inside",
         }) {
        INFO(line);
        REQUIRE(std::ranges::count(session.world().trace, line) == 1);
    }
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.issue("MoveTo", "worker01", -800, 1100, 1000);
    session.run_until(10000);
    // The worker's lines from his move on, and what the mission hears of the triggers.
    std::vector<std::string> lines = containing(scenario_lines(session.world()), {"#1711 'worker01' action 79", "OnTrigger", "trigger '", "return Mission01::OnTrigger"});
    lines.erase(lines.begin(), std::ranges::find(lines, "1.050 start #1711 'worker01' action 79 move from (-1500.99, 1259.85, -782.00) to (-800.00, 1100.00, -781.32)"));
    REQUIRE(lines == std::vector<std::string>{
                "1.050 start #1711 'worker01' action 79 move from (-1500.99, 1259.85, -782.00) to (-800.00, 1100.00, -781.32)",
                "1.050 enter Mission01::OnPreAction('EActionFindPath', #1711 'worker01' action 79) [load 104]",
                // Straight, the way is 718.99 units; over the mesh it bends at a corner.
                "1.100 route #1711 'worker01' action 79 over the ground: 2 points, 719.31 units",
                // target_church reports vehicles only (kinds 2), move_plank persons (kinds 4): from
                // the tick the worker's circle first overlaps its outline, 8 ticks before his
                // origin crosses it.
                "5.550 trigger 'move_plank': #1711 'worker01' entered",
                "5.550 enter Mission01::OnTrigger('move_plank', #1711 'worker01') [load 104]",
                // GetType matched ACTOR_PERSON and Person p(Collider) wrapped the worker, whose
                // prototype's Role is a civilian's, so no hint plays.
                "5.550 return Mission01::OnTrigger",
                "8.250 finish #1711 'worker01' action 79 move at (-800.00, 1100.00, -781.32)",
                "8.250 enter Mission01::OnPostAction('EActionFindPath', #1711 'worker01' action 79) [load 104]",
            });
    // OnTrigger ran on each tick: 200 times for the injured person lying in move_plank and 90 for
    // the worker. MoveTo asked its caller's type once.
    REQUIRE(session.executed().at("int Actor::GetType()") == 291);
    REQUIRE(session.executed().at("Person(Actor*)") == 290);
    REQUIRE(session.executed().at("int Person::GetRole()") == 290);
    REQUIRE_FALSE(session.failed());
    REQUIRE(session.capture().find("trigger 0 'target_church' inside\ntrigger 1 'move_plank' inside ") != std::string::npos);
}

// Needs a lawful installation, as above. The two entries the first probe run measured on the
// original (inventory section 8): each object stands where the original's samples had it in the
// last tick without OnTrigger and the first with it, and the same on its way out.
TEST_CASE("Mission 01's triggers hold a firefighter and an RTW where the original reported them and not a tick farther out") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    content::E4mMap map = mission_01(roots);
    map.objects.push_back(placed(16, 200001, "probe_t1", {-1400, 1000, -782}));
    map.objects.back().prototype = "mod:Prototypes/Persons/Fire Department/firefighternorm.e4p";
    // The RTW faces +x, as it did driving in and reversing out.
    map.objects.push_back(placed(8, 200002, "probe_v1", {-2000, -408.7f, -782}));
    map.objects.back().prototype = "mod:Prototypes/Vehicles/Ambulance/rtw.e4p";
    game::Session session(roots, map, "mod:Maps/m01.e4m");
    game::World& world = session.world();
    const auto trigger = [&](const std::string& name) -> const game::Trigger& { return *std::ranges::find(world.triggers, name, &game::Trigger::name); };
    const auto holds = [&](const std::string& name, std::string_view object, float x, float y) {
        const game::Entity entity = session.find_object(object);
        world.registry.get<game::Position>(entity).value = {x, y, -782};
        return game::in_trigger(world, trigger(name), entity);
    };
    // Over move_plank's south-west edge: 38.0 and 31.4 units outside it walking in, 32.6 and 38.8
    // walking out.
    CHECK_FALSE(holds("move_plank", "probe_t1", -1110.7f, 1022.6f));
    CHECK(holds("move_plank", "probe_t1", -1100.7f, 1023.4f));
    CHECK(holds("move_plank", "probe_t1", -1085.8f, 1010.8f));
    CHECK_FALSE(holds("move_plank", "probe_t1", -1095.5f, 1010.3f));
    // Over target_church's west edge at x = -1618: 119.9 and 82.8 units short of it driving in,
    // 94.8 and 113.4 reversing out.
    CHECK_FALSE(holds("target_church", "probe_v1", -1737.9f, -408.7f));
    CHECK(holds("target_church", "probe_v1", -1700.8f, -408.7f));
    CHECK(holds("target_church", "probe_v1", -1712.8f, -405.0f));
    CHECK_FALSE(holds("target_church", "probe_v1", -1731.4f, -405.0f));
    // target_church, of Vehicles alone, never reported the firefighter who walked into it.
    CHECK_FALSE(game::reports(world, trigger("target_church"), session.find_object("probe_t1")));
    CHECK(game::reports(world, trigger("target_church"), session.find_object("probe_v1")));
    CHECK(game::reports(world, trigger("move_plank"), session.find_object("probe_t1")));
}

// Needs a lawful installation with Los Angeles Mod v2.1, as above. The tutorial places an
// engineer beside an FGRI, which LA's EnterCar takes him into without asking his person type.
TEST_CASE("Installed EnterCar, MoveTo and EmptyCar take the tutorial's engineer into his vehicle, drive it by street and let him out") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const std::vector<std::filesystem::path> roots{mod_directory, data_directory};
    const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/tutorial.e4m")));
    game::Session session(roots, map, "mod:Maps/tutorial.e4m");
    session.load_commands();
    session.issue("EnterCar", "engineer", "engineer_vehicle", 1000);
    session.issue("MoveTo", "engineer_vehicle", -640, -980, 12000);
    session.issue("EmptyCar", "engineer_vehicle", "engineer_vehicle", 45000);
    session.run_until(46000);
    const game::World& world = session.world();
    const auto has = [&](std::string_view line) { return std::ranges::find(world.trace, line) != world.trace.end(); };
    CHECK(has("1.000 issue EnterCar [load 10 mod:Scripts/Game/Command/entercar.script from root 0] to #16272 'engineer' at #2440 'engineer_vehicle'"));
    // Beside the FGRI's end, not halfway into it.
    CHECK(has("1.050 start #16272 'engineer' action 47 move from (363.49, 2636.53, -782.00) to (506.45, 2683.34, -782.00)"));
    CHECK(has("2.550 enter #16272 'engineer' into #2440 'engineer_vehicle' (action 49): passenger 1 of 1"));
    CHECK(has("12.100 route #2440 'engineer_vehicle' action 57 by street: 15 points, 6573.25 units"));
    CHECK(has("21.300 finish #2440 'engineer_vehicle' action 57 move at (-640.00, -980.00, -782.00)"));
    CHECK(has("45.600 leave #16272 'engineer' from #2440 'engineer_vehicle' (action 61) at (-736.28, -1031.20, -782.00)"));
    CHECK(std::abs(position(session, "engineer")[0] + 736.28f) < 0.01f);
    CHECK(std::abs(position(session, "engineer")[1] + 1031.20f) < 0.01f);
    REQUIRE_FALSE(session.failed());
}

// Needs a lawful installation with Los Angeles Mod v2.1, as above.
TEST_CASE("With the world's host, most installed command and mission objects construct") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    // Files, objects, objects constructed, files that loaded without an error.
    const auto count = [](const std::filesystem::path& root, std::string_view directory) {
        std::vector<std::size_t> totals(4);
        game::Session session({root}, content::E4mMap{}, "none");
        for (const auto& entry : std::filesystem::directory_iterator(root / "Scripts" / "Game" / directory)) {
            if (entry.path().extension() != ".script") continue;
            const game::Load& load = session.load("mod:Scripts/Game/" + std::string(directory) + "/" + entry.path().filename().string());
            ++totals[0];
            totals[3] += load.module->errors().empty();
            for (const script::Module::Instance& instance : load.module->instances()) {
                ++totals[1];
                totals[2] += !instance.error;
            }
        }
        return totals;
    };
    // Every command object constructs since T08 item 3 registered TargetPoint and VehicleType.
    CHECK(count(data_directory, "Command") == std::vector<std::size_t>{103, 107, 107, 103});
    // Every mission object constructs since T09 registered the calls the campaign's constructors
    // make, and every file loads since d01's char initialised with a string holds the string.
    CHECK(count(data_directory, "Mission") == std::vector<std::size_t>{25, 25, 25, 25});
    CHECK(count(mod_directory, "Command") == std::vector<std::size_t>{102, 242, 242, 102});
    CHECK(count(mod_directory, "Mission") == std::vector<std::size_t>{15, 11, 11, 15});
}

// Needs a lawful installation with Los Angeles Mod v2.1, as above.
TEST_CASE("Installed maps join their streets into one network, and a vehicle drives across mission 01's map by street") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");
    const std::filesystem::path data = data_directory, mod = mod_directory;
    const std::vector<content::TerrainRule> rules = content::read_terrain_rules(content::read_file(data / "Specs/terrain.xml"));

    // From the first lane, every lane of a map's land streets can be reached.
    std::size_t maps = 0, joined = 0;
    for (const std::filesystem::path& directory : {data / "Maps", mod / "Maps"}) {
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (entry.path().extension() != ".e4m") continue;
            const game::Navigation navigation = game::build_navigation(content::read_e4m(content::read_file(entry.path())), rules);
            const game::Network& network = navigation.land;
            if (network.lanes.empty()) continue;
            ++maps;
            std::vector<bool> reached(network.lanes.size());
            std::vector<std::uint32_t> open{0};
            reached[0] = true;
            while (!open.empty()) {
                const game::Lane& lane = network.lanes[open.back()];
                open.pop_back();
                for (std::uint32_t t = lane.first_turn; t < lane.first_turn + lane.turns; ++t) {
                    if (!reached[network.turns[t].to]) open.push_back(network.turns[t].to);
                    reached[network.turns[t].to] = true;
                }
            }
            INFO(entry.path().filename().string());
            CHECK(std::ranges::count(reached, false) == 0);
            joined += std::ranges::count(reached, false) == 0;
        }
    }
    REQUIRE(maps == 42);
    REQUIRE(joined == maps);

    const std::vector<std::filesystem::path> roots{data};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    REQUIRE(with_word(session.world().trace, "0.000 navigation: 8 areas, 8 streets in 90 lanes, 0 waterways in 0 lanes, 15 paths").size() == 1);
    session.move("#15434", 2600, -2700, 1000);
    session.run_until(70000);
    REQUIRE(with_word(session.world().trace, "#15434 'Unnamed' action") == std::vector<std::string>{
                "1.000 push #15434 'Unnamed' action 79 move to (2600.00, -2700.00, -782.00) flag false newlist queue [79]",
                "1.050 start #15434 'Unnamed' action 79 move from (-503.32, 3679.84, -782.00) to (2600.00, -2700.00, -782.00)",
                // On the lanes that go its way, which is 3,033 units longer than the shortest.
                "1.100 route #15434 'Unnamed' action 79 by street: 39 points, 13021.48 units",
                "68.600 finish #15434 'Unnamed' action 79 move at (2600.00, -2700.00, -782.00)",
            });
}

namespace {
// Written for these tests: personnel unit files under two of Data's unit IDs and one of a mod's
// own, a person of each, a squad member of no unit, and a civilian prototype the map makes a
// gangster; a command reading their kinds and roles, and one that plays a hint and asks whether
// its target is a civil car.
constexpr std::string_view kind_orders = R"(
int gType;
bool gTeam;
int gRole;
bool gCivil;
object Ask : CommandScript
{
	Ask() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		Person t(Target);
		PersonType type = p.GetPersonType();
		gType = 0;
		if (type == PT_DOCTOR) gType = 1;
		else if (type == PT_PARAMEDIC) gType = 2;
		else if (type == PT_NOSQUAD) gType = 3;
		gTeam = p.IsParamedicTeam();
		gRole = t.GetRole();
	}
};
object Hint : CommandScript
{
	Hint() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		gCivil = v.IsCivilCar();
		Mission::PlayHint("HINT_TEST");
		ScriptInterface::ShowMessageTickerTextForSinglePlayer(Caller, "MESSAGE_TEST");
	}
};
)";

void prepare_kinds(const Root& root) {
    root.write("Game/Command/kinds.script", kind_orders);
    const auto personnel = [&](std::string_view folder, std::string_view id, std::string_view levels) {
        put(root, "Units/Personnel/Test/" + std::string(folder) + "/unit.xml",
            "<unit id=\"" + std::string(id) + "\">\n<freeplay><missions value=\"22\"><prototypes>" + std::string(levels) +
                "</prototypes><price value=\"25\" /><space value=\"1\" /></missions></freeplay>\n</unit>\n");
    };
    personnel("010DOCTOR", "DOCTOR",
              "<prototype name=\"mod:Prototypes/medic.e4p\" alternative=\"mod:Prototypes/medic_f.e4p\" level=\"0\"/>"
              "<prototype name=\"mod:Prototypes/medic_up.e4p\" level=\"2\"/>");
    personnel("020TEAM", "PARAMEDICS", "<prototype name=\"mod:Prototypes/team.e4p\" level=\"0\"/>");
    personnel("030BEARERS", "BEARERS", "<prototype name=\"mod:Prototypes/bearers.e4p\" level=\"0\"/>");
    for (const char* name : {"medic", "medic_f", "medic_up", "team", "bearers", "loner"}) {
        put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    }
    put(root, "Prototypes/thug.e4p", unit_file("mod:Prototypes/thug.e4p", {{"Role", 1}}));
    put(root, "Prototypes/cab.e4p", unit_file("mod:Prototypes/cab.e4p", {{"TaskType", 25}}));
    put(root, "Prototypes/rescuer.e4p", unit_file("mod:Prototypes/rescuer.e4p", {{"TaskType", 7}}));
}

content::E4mMap kinds_map() {
    content::E4mMap map = yard();
    map.objects.clear();
    std::uint32_t id = 900;
    for (const char* name : {"medic", "medic_f", "medic_up", "team", "bearers", "loner", "thug"}) {
        ++id;
        content::E4mObject person = placed(16, id, name, {static_cast<float>(id - 900) * 100, 0, -782});
        person.commands = {"Ask"};
        person.role = std::string_view(name) == "thug" ? 3 : 2;
        map.objects.push_back(person);
    }
    map.objects.push_back(placed(8, 910, "cab", {0, 500, -782}));
    map.objects.push_back(placed(8, 911, "rescuer", {500, 500, -782}));
    return map;
}
}

TEST_CASE("A person is of the kind whose unit file lists its prototype, by Data's unit IDs, and the map gives each person its role") {
    const Root root("openem4-game-kinds");
    prepare_kinds(root);
    game::Session session({root.path}, kinds_map(), "freeplay");
    session.load_commands();
    const auto ask = [&](std::string_view caller) {
        issue_now(session, "Ask", caller, "thug");
        REQUIRE_FALSE(session.failed());
        const std::string capture = session.capture();
        return global(capture, "gType") + ", " + global(capture, "gTeam");
    };
    // Any level and the female alternative of a unit's prototypes; a paramedic team is the
    // PARAMEDICS unit's kind; a unit of another ID and a prototype no unit lists are no kind.
    CHECK(ask("medic") == "gType = int 1, gTeam = false");
    CHECK(ask("medic_f") == "gType = int 1, gTeam = false");
    CHECK(ask("medic_up") == "gType = int 1, gTeam = false");
    CHECK(ask("team") == "gType = int 2, gTeam = true");
    CHECK(ask("bearers") == "gType = int 3, gTeam = false");
    CHECK(ask("loner") == "gType = int 3, gTeam = false");
    // The civilian prototype is a gangster where the map says so, and the capture writes roles.
    CHECK(global(session.capture(), "gRole") == "gRole = int 3");
    CHECK(session.capture().find("'thug' 'mod:Prototypes/thug.e4p' at ") != std::string::npos);
    CHECK(session.capture().find(" role 3 commands 'Ask'") != std::string::npos);

    const std::size_t before = session.world().trace.size();
    issue_now(session, "Hint", "medic", "cab");
    CHECK(global(session.capture(), "gCivil") == "gCivil = true");
    CHECK(with_word(lines_from(session.world(), before, false), "hint 'HINT_TEST'").size() == 1);
    CHECK(with_word(lines_from(session.world(), before, false), "hint 'MESSAGE_TEST'").size() == 1);
    issue_now(session, "Hint", "medic", "rescuer");
    CHECK(global(session.capture(), "gCivil") == "gCivil = false");
}

namespace {
// Written for these tests: fetching the shears from a vehicle's equipment door as the installed
// GetShears does, putting them away, setting equipment, and asking the object flags.
constexpr std::string_view equipment_orders = R"(
bool gHasShears;
bool gBlocked;
bool gEquipped;
int gHeld;
object Fetch : CommandScript
{
	Fetch() { SetValidTargets(ACTOR_VEHICLE | ACTOR_OBJECT); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject obj(Target);
		gHasShears = obj.IsFlagSet(OF_HAS_SHEARS);
		return Caller->GetEquipment() != EQUIP_SHEARS;
	}
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector TargetPos = Target->GetTargetPoint(Caller, TARGET_EQUIPMENTDOOR);
		Caller->PushActionMove(ACTION_NEWLIST, TargetPos);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionGetEquipment(ACTION_APPEND, Target, EQUIP_SHEARS);
	}
};
object Stow : CommandScript
{
	Stow() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionRemoveEquipment(ACTION_NEWLIST); }
};
object Look : CommandScript
{
	Look() { SetValidTargets(ACTOR_PERSON | ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject t(Target);
		gBlocked = t.IsFlagSet(OF_BLOCKED);
		gEquipped = Caller->IsEquipped();
		gHeld = Caller->GetEquipment();
	}
};
object Arm : CommandScript
{
	Arm() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetEquipment(EQUIP_FIREAXE); }
};
object ArmBadly : CommandScript
{
	ArmBadly() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetEquipment(EQUIP_BOTTLE); }
};
)";

// A flat map without navigation: a firefighter, a person the map flags as blocked, an engine
// whose prototype holds the shears and whose equipment door is at its back left, and a wagon
// that holds nothing.
content::E4mMap equipment_yard() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 951, "hand", {0, 0, -782}), placed(16, 952, "pinned", {0, 300, -782}), placed(8, 953, "engine", {500, 0, -782}),
                   placed(8, 954, "wagon", {-500, 0, -782})};
    map.objects[1].flags = 0x80000100;
    map.objects[2].flags = 0x20990;
    for (content::E4mObject& object : map.objects) object.commands = {"Fetch", "Stow", "Look", "Arm", "ArmBadly"};
    return map;
}

void prepare_equipment(const Root& root) {
    root.write("Game/Command/equipment.script", equipment_orders);
    for (const char* name : {"hand", "pinned"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    put(root, "Prototypes/engine.e4p", unit_file("mod:Prototypes/engine.e4p", {{"TaskType", 7}, {"Flags", 0x20990}}, {{2, {60, -40, 50}}, {1, {-100, -60, 50}}}));
    put(root, "Prototypes/wagon.e4p", unit_file("mod:Prototypes/wagon.e4p", {{"TaskType", 7}}));
}
}

TEST_CASE("A person fetches the shears at a vehicle's equipment door and puts them away, and the object flags say what an object holds and who is blocked") {
    const Root root("openem4-game-equipment");
    prepare_equipment(root);
    game::Session session({root.path}, equipment_yard(), "freeplay");
    session.load_commands();
    const game::World& world = session.world();

    // The wagon holds no shears; the map gives the engine its flags.
    issue_now(session, "Fetch", "hand", "wagon");
    CHECK(global(session.capture(), "gHasShears") == "gHasShears = false");
    std::size_t before = world.trace.size();
    issue_now(session, "Fetch", "hand", "engine");
    CHECK(global(session.capture(), "gHasShears") == "gHasShears = true");
    session.run_until(8000);
    REQUIRE_FALSE(session.failed());
    // The equipment door at (-100, -60) in the engine's model, 60 out from its side.
    CHECK(with_word(lines_from(world, before), "equip ") == std::vector<std::string>{
              "0.000 push #951 'hand' action 6 equip shears from #953 'engine' append queue [4 5 6]",
              "4.350 start #951 'hand' action 6 equip shears from #953 'engine'",
              "5.800 equip #951 'hand' with shears (from #953 'engine', action 6)",
          });
    CHECK(position(session, "hand") == game::Vec3{400, -120, -782});
    issue_now(session, "Look", "hand", "pinned");
    std::string capture = session.capture();
    CHECK(global(capture, "gBlocked") == "gBlocked = true");
    CHECK(global(capture, "gEquipped") == "gEquipped = true");
    CHECK(global(capture, "gHeld") == "gHeld = int 2");
    CHECK(capture.find("'hand' 'mod:Prototypes/hand.e4p' at 43c80000 c2f00000 c4438000 selectable role 2 tool 2 facing ") != std::string::npos);
    CHECK(capture.find("'pinned' 'mod:Prototypes/pinned.e4p' at 00000000 43960000 c4438000 selectable role 2 flags 80000100 commands") != std::string::npos);
    CHECK(capture.find("'engine' 'mod:Prototypes/engine.e4p' at 43fa0000 00000000 c4438000 selectable flags 00020990 commands") != std::string::npos);
    // The shears stay with the person when the vehicle they came from is gone.
    game::remove_object(session.world(), session.find_object("engine"));
    CHECK(session.capture().find("'hand' 'mod:Prototypes/hand.e4p' at 43c80000 c2f00000 c4438000 selectable role 2 tool 2 facing ") != std::string::npos);

    // Put away; set directly; a bottle is nothing this world has.
    issue_now(session, "Stow", "hand", "hand");
    session.run_until(world.now_ms + 50);
    CHECK(world.trace.back().ends_with("unequip #951 'hand': shears (action 7)"));
    before = world.trace.size();
    issue_now(session, "Arm", "hand", 0, 0);
    CHECK(with_word(lines_from(world, before), "equip #951 'hand' with axe (SetEquipment)").size() == 1);
    before = world.trace.size();
    issue_now(session, "ArmBadly", "hand", 0, 0);
    CHECK(with_word(lines_from(world, before), "EQUIP_BOTTLE is nothing this world has: no vehicle or object gives it and no map's person holds it").size() == 1);
    CHECK(session.capture().find("'hand' 'mod:Prototypes/hand.e4p' at 43c80000 c2f00000 c4438000 selectable role 2 tool 8 facing ") != std::string::npos);
}

namespace {
// Written for these tests: treating a person as the installed Heal does, and reading a patient.
constexpr std::string_view treatment_orders = R"(
bool gHealing;
bool gInjured;
bool gClassified;
bool gDead;
float gLife;
float gMax;
object Treat : CommandScript
{
	Treat() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_TREATMENT);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionHeal(ACTION_APPEND, Target);
	}
};
object TreatBadly : CommandScript
{
	TreatBadly() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionHeal(ACTION_NEWLIST, Target);
		Missing();
	}
};
object Check : CommandScript
{
	Check() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person t(Target);
		gHealing = t.IsHealing();
		gInjured = t.IsInjured();
		gClassified = t.IsClassified();
		gDead = t.IsDead();
		gLife = t.GetLife();
		gMax = t.GetMaxLife();
	}
};
)";

// A flat map without navigation: a doctor, a patient the map injures with life 800, losing 1 a
// second and regaining 20 under treatment, and another a second's loss from death.
content::E4mMap ward() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 961, "doc", {0, 0, -782}), placed(16, 962, "patient", {300, 0, -782}), placed(16, 963, "faint", {0, 400, -782})};
    for (content::E4mObject& object : map.objects) object.commands = {"Treat", "TreatBadly", "Check"};
    for (content::E4mObject* injured : {&map.objects[1], &map.objects[2]}) {
        injured->injured = true;
        injured->health = 0;
        injured->life_drain = 1;
        injured->life_gain = 20;
    }
    map.objects[1].life = 800;
    map.objects[2].life = -29;
    return map;
}

void prepare_ward(const Root& root) {
    root.write("Game/Command/treatment.script", treatment_orders);
    put(root, "Prototypes/doc.e4p", unit_file("mod:Prototypes/doc.e4p", {{"Role", 2}}));
    for (const char* name : {"patient", "faint"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 1}}));
}
}

TEST_CASE("An injured person loses life, treated or not, and dies at -30; a treatment classifies it and, once it has lasted 3.5 seconds, gives life back until another order ends it") {
    const Root root("openem4-game-treatment");
    prepare_ward(root);
    game::Session session({root.path}, ward(), "freeplay");
    session.load_commands();
    const game::World& world = session.world();
    const auto check = [&](std::string_view patient) {
        issue_now(session, "Check", "doc", patient);
        const std::string capture = session.capture();
        return global(capture, "gHealing") + ", " + global(capture, "gInjured") + ", " + global(capture, "gClassified") + ", " + global(capture, "gDead") + ", " +
               global(capture, "gLife");
    };
    CHECK(check("patient") == "gHealing = false, gInjured = true, gClassified = false, gDead = false, gLife = float 44480000");

    // A callback that fails after pushing a treatment leaves it queued.
    issue_now(session, "TreatBadly", "doc", "patient");
    CHECK(world.registry.all_of<game::Actions>(session.find_object("doc")));

    std::size_t before = world.trace.size();
    issue_now(session, "Treat", "doc", "patient");
    session.run_until(3000);
    // Below no life the faint one loses half its drain a second, so it dies after 2 s; the doctor
    // reaches the point beside the patient at 2.6 s.
    CHECK(with_word(lines_from(world, before), "die ") == std::vector<std::string>{"2.050 die #963 'faint'"});
    CHECK(with_word(lines_from(world, before), "treat ") == std::vector<std::string>{
              "0.000 push #961 'doc' action 4 treat #962 'patient' append queue [2 3 4]",
              "2.650 start #961 'doc' action 4 treat #962 'patient'",
              "2.650 treat #962 'patient' by #961 'doc' (action 4): life 797.35, gain 20.00 a second",
          });
    CHECK(position(session, "doc") == game::Vec3{249, 0, -782});
    CHECK(check("patient") == "gHealing = true, gInjured = true, gClassified = true, gDead = false, gLife = float 4447400c");
    CHECK(check("faint") == "gHealing = false, gInjured = true, gClassified = false, gDead = true, gLife = float c1f0332b");
    CHECK(session.capture().find("  condition injured 1 dead 1 classified 0 arrested 0 life c1f0332b health 00000000 drain 3f800000 gain 41a00000\n") != std::string::npos);

    // Ordered away at 5 s, the doctor leaves the patient classified, with nothing gained.
    session.move("doc", -500, 0, 5000);
    session.run_until(8000);
    CHECK(check("patient") == "gHealing = false, gInjured = true, gClassified = true, gDead = false, gLife = float 44460020");
    CHECK(with_word(lines_from(world, before), "remove #961 'doc' action 4 heal: aborted at (249.00, 0.00, -782.00)").size() == 1);

    // The dead are refused; treated again, the patient is whole, still injured and still treated,
    // each tick's gain making good the tick's loss.
    before = world.trace.size();
    issue_now(session, "Treat", "doc", "faint");
    session.run_until(15000);
    issue_now(session, "Treat", "doc", "patient");
    session.run_until(40000);
    CHECK(check("patient") == "gHealing = true, gInjured = true, gClassified = true, gDead = false, gLife = float 4479fccd");
    CHECK(with_word(lines_from(world, before), "by #961 'doc'") == std::vector<std::string>{
              "11.700 treat #963 'faint' by #961 'doc' refused: #963 'faint' is dead",
              "19.300 treat #962 'patient' by #961 'doc' (action 11): life 780.70, gain 20.00 a second",
          });
    CHECK(with_word(lines_from(world, before), "finish #961 'doc' action 11").empty());
}

namespace {
// Written for these tests: lifting a person as the installed Lift does, getting into a vehicle
// with it as EnterCar does, putting it in as PutInCar does, deleting it, and asking who carries
// whom.
constexpr std::string_view carrying_orders = R"(
bool gCarrying;
bool gCarried;
bool gInSelection;
int gCarriedID;
object Carry : CommandScript
{
	Carry() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_TOUCHPERSON);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionLift(ACTION_APPEND, Target);
	}
};
object Board : CommandScript
{
	Board() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_REARDOOR);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionEnterCar(ACTION_APPEND, Target);
	}
};
object Load : CommandScript
{
	Load() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector TargetPos = Target->GetTargetPoint(Caller, TARGET_REARDOOR);
		Caller->PushActionMove(ACTION_NEWLIST, TargetPos);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionPutInCar(ACTION_APPEND, Target);
	}
};
object Drop : CommandScript
{
	Drop() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject doomed(Target); Game::RemoveGameObject(&doomed); }
};
object Who : CommandScript
{
	Who() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		Person t(Target);
		gCarrying = p.IsCarryingPerson();
		gCarried = t.IsCarried();
		gInSelection = Game::IsParamedicWithInjuredInSelection(Caller);
		Person carried = p.GetCarried();
		gCarriedID = carried.IsValid() ? carried.GetID() : -1;
	}
};
)";

// A flat map without navigation: a paramedic team, a firefighter, three injured persons, a van
// with two passenger seats and one transport seat, its passenger door at its front left and its
// rear door at its back, and a car without transport seats.
content::E4mMap stretcher_yard() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 971, "team", {0, 0, -782}),      placed(16, 972, "helper", {0, -300, -782}), placed(16, 973, "hurt", {200, 0, -782}),
                   placed(16, 974, "hurt2", {200, -300, -782}), placed(16, 975, "hurt3", {200, 300, -782}),  placed(8, 976, "van", {600, 0, -782}),
                   placed(16, 978, "hurt4", {200, -600, -782}),
                   placed(8, 977, "coupe", {-600, 0, -782})};
    for (content::E4mObject& object : map.objects) object.commands = {"Carry", "Board", "Load", "Drop", "Who"};
    for (content::E4mObject* injured : {&map.objects[2], &map.objects[3], &map.objects[4], &map.objects[6]}) {
        injured->injured = true;
        injured->health = 0;
        injured->life = 500;
        injured->life_drain = 1;
    }
    map.objects[4].life = 30;
    return map;
}

void prepare_stretcher(const Root& root) {
    root.write("Game/Command/carrying.script", carrying_orders);
    put(root, "Units/Personnel/Test/020TEAM/unit.xml",
        "<unit id=\"PARAMEDICS\"><freeplay><missions value=\"22\"><prototypes><prototype name=\"mod:Prototypes/team.e4p\" level=\"0\"/></prototypes>"
        "<price value=\"25\" /><space value=\"1\" /></missions></freeplay></unit>");
    for (const char* name : {"team", "helper"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    for (const char* name : {"hurt", "hurt2", "hurt3", "hurt4"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 1}}));
    put(root, "Prototypes/van.e4p", unit_file("mod:Prototypes/van.e4p", {{"TaskType", 24}, {"NumPassengers", 2}, {"NumTransports", 1}}, {{2, {60, -40, 50}}, {3, {-150, 0, 60}}}));
    put(root, "Prototypes/coupe.e4p", unit_file("mod:Prototypes/coupe.e4p", {{"TaskType", 17}, {"NumPassengers", 2}, {"NumTransports", 1}}, {{3, {-150, 0, 60}}}));
}
}

TEST_CASE("A team lifts a person and carries it, gets into a vehicle with it in a transport seat or puts it in, and a deletion or death leaves no one held by no one") {
    const Root root("openem4-game-carrying");
    prepare_stretcher(root);
    game::Session session({root.path}, stretcher_yard(), "freeplay");
    session.load_commands();
    const game::World& world = session.world();

    std::size_t before = world.trace.size();
    issue_now(session, "Carry", "team", "hurt");
    session.select({"team"});
    session.run_until(3000);
    CHECK(with_word(lines_from(world, before), "carry ") == std::vector<std::string>{"2.500 carry #973 'hurt' by #971 'team' (action 3)"});
    issue_now(session, "Who", "team", "hurt");
    std::string capture = session.capture();
    CHECK(global(capture, "gCarrying") == "gCarrying = true");
    CHECK(global(capture, "gCarried") == "gCarried = true");
    CHECK(global(capture, "gInSelection") == "gInSelection = true");
    CHECK(global(capture, "gCarriedID") == "gCarriedID = int 973");
    CHECK(capture.find(" carries 3 ") != std::string::npos);
    CHECK(world.registry.get<game::Held>(session.find_object("hurt")).by == session.find_object("team"));

    // Carried, it goes where the team goes, and a move of its own fails.
    session.move("team", 0, 300, 3000);
    session.move("hurt", 0, -300, 3000);
    session.run_until(8000);
    CHECK(position(session, "hurt") == position(session, "team"));
    CHECK(with_word(lines_from(world, before), "fail #973 'hurt' action").size() == 1);

    // The helper lifts the faint person, who dies carried and stays carried, and puts it into the
    // coupe; then the coupe has no free transport seat for the team's person, and the van takes it
    // as a transport and the team as a passenger.
    before = world.trace.size();
    issue_now(session, "Carry", "helper", "hurt3");
    session.run_until(32000);
    issue_now(session, "Load", "helper", "coupe");
    session.run_until(45000);
    issue_now(session, "Board", "team", "coupe");
    session.run_until(55000);
    issue_now(session, "Board", "team", "van");
    session.run_until(70000);
    // Deleted while carried, a person frees its holder; a holder deleted puts its person down.
    issue_now(session, "Carry", "helper", "hurt2");
    session.run_until(90000);
    issue_now(session, "Drop", "team", "hurt2");
    issue_now(session, "Carry", "helper", "hurt4");
    session.run_until(110000);
    const game::Vec3 dropped = position(session, "helper");
    issue_now(session, "Drop", "hurt4", "helper");
    CHECK(position(session, "hurt4") == dropped);
    const std::vector<std::string> lines = lines_from(world, before);
    CHECK(with_word(lines, "die ") == std::vector<std::string>{"30.050 die #975 'hurt3'"});
    CHECK(with_word(lines, "release #") == std::vector<std::string>{
              "42.250 release #975 'hurt3' from #972 'helper': put into #977 'coupe'",
              "67.700 release #973 'hurt' from #971 'team': taken into #976 'van'",
              "90.000 release #974 'hurt2' from #972 'helper': it was deleted",
              "110.000 release #978 'hurt4' from #972 'helper': its holder was deleted",
          });
    CHECK(with_word(lines, "transport 1 of 1") == std::vector<std::string>{
              "42.250 enter #975 'hurt3' into #977 'coupe' (action 11 by #972 'helper'): transport 1 of 1",
              "67.700 enter #973 'hurt' into #976 'van' (action 17 by #971 'team'): transport 1 of 1",
          });
    CHECK(with_word(lines, "refused") == std::vector<std::string>{"53.800 enter #971 'team' refused: #977 'coupe' has no free transport seat (1 of 1 taken)"});
    // Nobody is left held: the dead person sits in the coupe, the carried one in the van.
    CHECK(world.registry.view<game::Holding>().empty());
    CHECK(world.registry.view<game::Held>().empty());
    CHECK(session.capture().find("  condition injured 1 dead 1 classified 0 arrested 0 life bd4c19fb health 00000000 drain 3f800000") != std::string::npos);
}

namespace {
// Written for these tests: arresting a person as the installed Arrest does and putting it into a
// car as PutInCar does, and reading its state.
constexpr std::string_view arrest_orders = R"(
int gState;
bool gArrested;
bool gLinked;
int gArrestedID;
bool gArresting;
object Cuff : CommandScript
{
	Cuff() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_FOLLOW);
		Person t(Target);
		Caller->PushActionArrest(ACTION_APPEND, Target, t.GetRole() == ROLE_GANGSTER);
	}
};
object Jail : CommandScript
{
	Jail() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector TargetPos = Target->GetTargetPoint(Caller, TARGET_REARDOOR);
		Caller->PushActionMove(ACTION_NEWLIST, TargetPos);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionPutInCar(ACTION_APPEND, Target);
	}
};
object Gone : CommandScript
{
	Gone() { SetValidTargets(ACTOR_PERSON | ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject doomed(Target); Game::RemoveGameObject(&doomed); }
};
object State : CommandScript
{
	State() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		Person t(Target);
		gState = t.GetState();
		gArrested = t.IsArrested();
		gLinked = p.IsLinkedWithPerson();
		gArrestedID = p.GetArrestedID();
		gArresting = Caller->IsCurrentAction("EActionArrestPerson");
	}
};
)";

// A flat map without navigation: two officers, two gangsters by the map's role and a patrol car
// with one transport seat and its rear door at its back.
content::E4mMap beat() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 981, "cop", {0, 0, -782}),    placed(16, 982, "cop2", {0, -400, -782}), placed(16, 983, "crook", {300, 0, -782}),
                   placed(16, 984, "crook2", {300, -400, -782}), placed(8, 985, "patrol", {-500, 0, -782})};
    for (content::E4mObject& object : map.objects) object.commands = {"Cuff", "Jail", "Gone", "State"};
    map.objects[2].role = map.objects[3].role = 3;
    return map;
}

void prepare_beat(const Root& root) {
    root.write("Game/Command/arrest.script", arrest_orders);
    for (const char* name : {"cop", "cop2"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    for (const char* name : {"crook", "crook2"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 1}}));
    put(root, "Prototypes/patrol.e4p", unit_file("mod:Prototypes/patrol.e4p", {{"TaskType", 17}, {"NumPassengers", 2}, {"NumTransports", 1}}, {{2, {60, -40, 50}}, {3, {-150, 0, 60}}}));
}
}

TEST_CASE("An officer arrests a gangster after the arrest's time and leads it into a patrol car; ordered away it arrests no one, and deleted it frees its prisoner") {
    const Root root("openem4-game-arrest");
    prepare_beat(root);
    game::Session session({root.path}, beat(), "freeplay");
    session.load_commands();
    const game::World& world = session.world();
    const auto state = [&](std::string_view officer, std::string_view person) {
        issue_now(session, "State", officer, person);
        const std::string capture = session.capture();
        return global(capture, "gState") + ", " + global(capture, "gArrested") + ", " + global(capture, "gLinked") + ", " + global(capture, "gArrestedID");
    };
    CHECK(state("cop", "crook") == "gState = int 0, gArrested = false, gLinked = false, gArrestedID = int -1");

    // Ordered away during the arrest, the officer arrests no one.
    std::size_t before = world.trace.size();
    issue_now(session, "Cuff", "cop2", "crook2");
    session.move("cop2", 0, -700, 2400);
    session.run_until(9000);
    CHECK(with_word(lines_from(world, before), "action 2 arrest") == std::vector<std::string>{
              "0.000 push #982 'cop2' action 2 arrest #984 'crook2' fight true append queue [1 2]",
              "2.300 start #982 'cop2' action 2 arrest #984 'crook2' fight true",
              "2.400 remove #982 'cop2' action 2 arrest: aborted at (220.00, -400.00, -782.00)",
          });
    CHECK(state("cop2", "crook2") == "gState = int 0, gArrested = false, gLinked = false, gArrestedID = int -1");

    // Arrested 3 ticks after the arrest starts beside it, as on the original (inventory section 8),
    // the gangster is led into the car's transport seat. The action goes by the original's name.
    before = world.trace.size();
    issue_now(session, "Cuff", "cop", "crook");
    session.run_until(11400);
    CHECK(state("cop", "crook") == "gState = int 0, gArrested = false, gLinked = false, gArrestedID = int -1");
    CHECK(global(session.capture(), "gArresting") == "gArresting = true");
    session.run_until(15000);
    CHECK(state("cop", "crook") == "gState = int 0, gArrested = true, gLinked = true, gArrestedID = int 983");
    CHECK(session.capture().find(" leads 3 ") != std::string::npos);
    issue_now(session, "Jail", "cop", "patrol");
    session.run_until(30000);
    CHECK(with_word(lines_from(world, before), "crook' ") == std::vector<std::string>{
              "9.000 push #981 'cop' action 8 move to #983 'crook' wait flag false newlist queue [8]",
              "9.000 push #981 'cop' action 9 arrest #983 'crook' fight true append queue [8 9]",
              "11.300 start #981 'cop' action 9 arrest #983 'crook' fight true",
              "11.450 lead #983 'crook' by #981 'cop' (action 9)",
              "24.450 release #983 'crook' from #981 'cop': put into #985 'patrol'",
              "24.450 enter #983 'crook' into #985 'patrol' (action 12 by #981 'cop'): transport 1 of 1",
          });
    CHECK(state("cop", "crook") == "gState = int 0, gArrested = true, gLinked = false, gArrestedID = int -1");

    // The prisoner of an officer deleted while it leads stays arrested, as on the original; a car
    // deleted takes its prisoner along.
    before = world.trace.size();
    issue_now(session, "Cuff", "cop2", "crook2");
    session.run_until(40000);
    CHECK(state("cop2", "crook2") == "gState = int 0, gArrested = true, gLinked = true, gArrestedID = int 984");
    issue_now(session, "Gone", "cop", "cop2");
    CHECK(state("cop", "crook2") == "gState = int 0, gArrested = true, gLinked = false, gArrestedID = int -1");
    issue_now(session, "Gone", "cop", "patrol");
    CHECK(with_word(lines_from(world, before), "release #984 'crook2' from #982 'cop2': its holder was deleted").size() == 1);
    CHECK(with_word(lines_from(world, before), "delete #983 'crook'").size() == 1);
    CHECK(world.registry.view<game::Holding>().empty());
    CHECK(world.registry.view<game::Held>().empty());
}

namespace {
// Written for these tests: cutting a wreck open as the installed UseShears does.
constexpr std::string_view rescue_orders = R"(
bool gEnclosed;
object Cut : CommandScript
{
	Cut() { SetValidTargets(ACTOR_VEHICLE); }
	bool CheckTarget(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle veh(Target);
		gEnclosed = veh.HasEnclosedPerson();
		return !veh.IsPhysicsSimulationEnabled() && !veh.IsInsideWater() && !veh.IsCarried();
	}
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle veh(Target);
		Vector TargetPos = veh.GetTargetPoint(Caller, TARGET_SHEARSDOOR);
		Caller->PushActionMove(ACTION_NEWLIST, TargetPos);
		Caller->PushActionTurnTo(ACTION_APPEND, Target);
		Caller->PushActionUseEquipment(ACTION_APPEND, Target, childID, 6.0f);
	}
};
object Arm : CommandScript
{
	Arm() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetEquipment(EQUIP_SHEARS); }
};
object Grab : CommandScript
{
	Grab() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionLift(ACTION_NEWLIST, Target); }
};
)";

// A flat map without navigation: two firefighters, a wreck the map says encloses a person, the
// person standing beside it, and a wreck that encloses no one.
content::E4mMap crash_site() {
    content::E4mMap map = yard();
    map.objects = {placed(16, 991, "cutter", {0, 0, -782}), placed(16, 992, "idle", {0, 300, -782}), placed(8, 993, "wreck", {500, 0, -782}),
                   placed(16, 994, "trapped", {600, 150, -782}), placed(8, 995, "empty", {500, 600, -782})};
    for (content::E4mObject& object : map.objects) object.commands = {"Cut", "Arm"};
    map.objects[2].flags = 0x991;
    map.objects[2].enclosed = "trapped";
    map.objects[3].injured = true;
    map.objects[3].health = 0;
    map.objects[3].life = 600;
    return map;
}

void prepare_crash(const Root& root) {
    root.write("Game/Command/rescue.script", rescue_orders);
    for (const char* name : {"cutter", "idle"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", 2}}));
    put(root, "Prototypes/trapped.e4p", unit_file("mod:Prototypes/trapped.e4p", {{"Role", 1}}));
    for (const char* name : {"wreck", "empty"}) put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"TaskType", 0}}, {{2, {60, -40, 50}}}));
}
}

TEST_CASE("The shears cut a wreck open in the time the command gives and free the person it encloses; ordered away midway, the cutter frees no one") {
    const Root root("openem4-game-rescue");
    prepare_crash(root);
    game::Session session({root.path}, crash_site(), "freeplay");
    session.load_commands();
    const game::World& world = session.world();
    REQUIRE(session.capture().find("'wreck' 'mod:Prototypes/wreck.e4p' at 43fa0000 00000000 c4438000 flags 00000991 encloses 4") != std::string::npos);
    // An enclosed person cannot be lifted before it is freed.
    issue_now(session, "Grab", "idle", "trapped");
    session.run_until(50);
    CHECK(world.trace.back() == "0.050 lift #994 'trapped' by #992 'idle' refused: #994 'trapped' is enclosed in #993 'wreck'");

    // Without the shears the command fails at its push.
    issue_now(session, "Cut", "idle", "wreck");
    CHECK(global(session.capture(), "gEnclosed") == "gEnclosed = true");
    CHECK(with_word(world.trace, "using nothing on #993 'wreck' is not implemented, only the shears on a vehicle").size() == 1);

    // Ordered away during the cut, the cutter leaves the person enclosed.
    issue_now(session, "Arm", "cutter", 0, 0);
    issue_now(session, "Arm", "idle", 0, 0);
    std::size_t before = world.trace.size();
    issue_now(session, "Cut", "idle", "wreck");
    session.move("idle", 0, 300, 10000);
    session.run_until(12000);
    CHECK(with_word(lines_from(world, before), "action 6 use") == std::vector<std::string>{
              "0.050 push #992 'idle' action 6 use shears on #993 'wreck' for 6.000 s append queue [4 5 6]",
              "9.450 start #992 'idle' action 6 use shears on #993 'wreck' for 6.000 s",
              "10.000 remove #992 'idle' action 6 use: aborted at (560.00, -100.00, -782.00)",
          });
    CHECK(session.capture().find("flags 00000991 encloses 4") != std::string::npos);

    // Cut for 6 s, the wreck frees the person at its door and loses OF_PERSON_ENCLOSED; a wreck
    // that encloses no one frees no one.
    before = world.trace.size();
    issue_now(session, "Cut", "cutter", "wreck");
    session.run_until(30000);
    issue_now(session, "Cut", "cutter", "wreck");
    CHECK(global(session.capture(), "gEnclosed") == "gEnclosed = false");
    issue_now(session, "Cut", "cutter", "empty");
    session.run_until(50000);
    const std::vector<std::string> lines = lines_from(world, before);
    CHECK(with_word(lines, "use shears on #993") == std::vector<std::string>{
              "12.000 push #991 'cutter' action 10 use shears on #993 'wreck' for 6.000 s append queue [8 9 10]",
              "19.800 start #991 'cutter' action 10 use shears on #993 'wreck' for 6.000 s",
              "30.000 push #991 'cutter' action 13 use shears on #993 'wreck' for 6.000 s append queue [11 12 13]",
          });
    CHECK(with_word(lines, "25.800 free #994 'trapped' from #993 'wreck' (action 10)").size() == 1);
    CHECK(with_word(lines, "25.800 place #994 'trapped' at (560.00, -100.00, -782.00)").size() == 1);
    CHECK(with_word(lines, "44.200 use #995 'empty' by #991 'cutter': it encloses no one").size() == 1);
    CHECK(session.capture().find("'wreck' 'mod:Prototypes/wreck.e4p' at 43fa0000 00000000 c4438000 flags 00000990 commands") != std::string::npos);
}

TEST_CASE("Treating, carrying, loading and arresting give the same trace and captures serially and on any number of workers, at any frame rate") {
    const Root root("openem4-game-handoff-workers");
    prepare_stretcher(root);
    root.write("Game/Command/treatment.script", treatment_orders);
    root.write("Game/Command/arrest.script", arrest_orders);
    put(root, "Prototypes/doc.e4p", unit_file("mod:Prototypes/doc.e4p", {{"Role", 2}}));
    content::E4mMap map = stretcher_yard();
    map.objects.push_back(placed(16, 979, "doc", {0, 300, -782}));
    map.objects.back().commands = {"Treat"};
    everywhere([&](jobs::Scheduler* jobs, const Drive& drive) {
        game::Session session({root.path}, map, "freeplay", jobs);
        session.load_commands();
        session.issue("Treat", "doc", "hurt", 1000);
        session.issue("Carry", "team", "hurt", 9000);
        session.move("team", -300, 300, 13000);
        session.issue("Board", "team", "van", 20000);
        session.issue("Carry", "helper", "hurt2", 1000);
        session.issue("Load", "helper", "coupe", 12000);
        session.issue("Cuff", "doc", "hurt3", 30000);
        std::vector<std::string> record;
        drive.to(session, 20000);
        record.push_back(session.capture());
        drive.to(session, 45000);
        record.push_back(session.capture());
        record.insert(record.end(), session.world().trace.begin(), session.world().trace.end());
        return record;
    });
}

// Needs a lawful installation, as above: the three scenarios of T08 item 3 part (c) through the
// installed Data commands.
TEST_CASE("Installed commands hand a patient to an RTW that leaves, put an arrested dealer into an STW that leaves, and free a person from a wreck") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const auto play = [&](std::string_view map_name, const std::function<void(game::Session&)>& orders, std::int64_t until) {
        const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, map_name)));
        auto session = std::make_unique<game::Session>(roots, map, map_name);
        session->load_commands();
        orders(*session);
        session->run_until(until);
        return session;
    };

    const auto medical = play("mod:Maps/m15.e4m", [](game::Session& session) {
        session.load_mission("mod:Scripts/Game/Mission/15.script");
        session.call("RTW", -1500, -1350, 1000);
        session.call("NEF", -1500, -1600, 1000);
        session.issue("EmptyCar", "#121018", "#121018", 50000);
        session.issue("EmptyCar", "#121021", "#121021", 50000);
        session.issue("Heal", "#121022", "#93573", 52000);
        session.issue("Lift", "#121020", "#93573", 110000);
        session.issue("EnterCar", "#121020", "#121018", 125000);
        session.issue("EnterCar", "#121019", "#121018", 140000);
        session.issue("GoHome", "#121018", "#121018", 160000);
    }, 200000);
    const std::vector<std::string>& m = medical->world().trace;
    CHECK(with_word(m, "treat #93573 'Unnamed' by #121022 'DOCTOR' (action 177): life 618.12, gain 6.00 a second").size() == 1);
    CHECK(with_word(m, "118.050 carry #93573 'Unnamed' by #121020 'PARAMEDICS' (action 209)").size() == 1);
    CHECK(with_word(m, "129.800 enter #93573 'Unnamed' into #121018 'RTW' (action 222 by #121020 'PARAMEDICS'): transport 1 of 1").size() == 1);
    CHECK(with_word(m, "180.900 leave map #121018 'RTW'").size() == 1);
    CHECK(with_word(m, "180.900 return Mission15::OnMissionLeft").size() == 4);

    const auto police = play("mod:Maps/m03.e4m", [](game::Session& session) {
        session.call("STW", -1200, -1500, 1000);
        session.issue("EmptyCar", "STW", "STW", 60000);
        session.issue("Arrest", "POLICEMAN", "dealer1", 62000);
        session.issue("PutInCar", "POLICEMAN", "STW", 80000);
        session.issue("EnterCar", "POLICEMAN", "STW", 95000);
        session.issue("GoHome", "STW", "STW", 110000);
    }, 140000);
    const std::vector<std::string>& p = police->world().trace;
    CHECK(with_word(p, "63.150 start #137909 'POLICEMAN' action 387 arrest #27362 'dealer1' fight true").size() == 1);
    CHECK(with_word(p, "82.100 enter #27362 'dealer1' into #137908 'STW' (action 464 by #137909 'POLICEMAN'): transport 1 of 2").size() == 1);
    CHECK(with_word(p, "128.350 leave map #137908 'STW' at (-12348.62, -1607.56, -782.00), occupants 2").size() == 1);
    CHECK_FALSE(police->failed());

    const auto rescue = play("mod:Maps/freeplay.e4m", [](game::Session& session) {
        session.call("RW", -8450, 7150, 1000);
        session.issue("EmptyCar", "RW", "RW", 70000);
        session.issue("GetShears", "FIREFIGHTER", "RW", 72000);
        session.issue("UseShears", "FIREFIGHTER", "ccar_12", 80000);
        session.issue("RemoveEquipment", "FIREFIGHTER", "FIREFIGHTER", 100000);
    }, 101000);
    const std::vector<std::string>& r = rescue->world().trace;
    CHECK(with_word(r, "74.200 equip #642985 'FIREFIGHTER' with shears (from #642984 'RW', action 227)").size() == 1);
    CHECK(with_word(r, "91.500 free #294875 'ccarp_12' from #294872 'ccar_12' (action 240)").size() == 1);
    CHECK(with_word(r, "100.050 unequip #642985 'FIREFIGHTER': shears (action 250)").size() == 1);
    CHECK_FALSE(rescue->failed());
}

namespace {
// Materials written for these tests. A brazier burns at once and long, and only when lit, as no
// neighbour's fire reaches its resistance; damp and dry wood differ
// only in cooling; straw catches quickly, oak slowly and only from a fire hotter than 40 where it
// stands; slate never burns; skin is a person's, hurt beyond 150; a tank explodes.
constexpr std::string_view fire_materials = R"(<Materials>
<material name="Brazier" combustion="1.00" maxtemp="200.00" burntime="1000.00" chargetime="0.00" cooling="0.00" heatres="99999.00" force="1.00" forceradius="1.00" explode="0" />
<material name="Damp" combustion="3000.00" maxtemp="150.00" burntime="60.00" chargetime="10.00" cooling="100.00" heatres="0.00" force="1.00" forceradius="1.00" explode="0" />
<material name="Dry" combustion="3000.00" maxtemp="150.00" burntime="60.00" chargetime="10.00" cooling="0.00" heatres="0.00" force="1.00" forceradius="1.00" explode="0" />
<material name="Straw" combustion="500.00" maxtemp="300.00" burntime="40.00" chargetime="20.00" cooling="20.00" heatres="0.00" force="1.00" forceradius="1.00" explode="0" />
<material name="Oak" combustion="4000.00" maxtemp="400.00" burntime="90.00" chargetime="30.00" cooling="10.00" heatres="40.00" force="1.00" forceradius="1.00" explode="0" />
<material name="Slate" combustion="999999.00" maxtemp="1.00" burntime="1.00" chargetime="1.00" cooling="100.00" heatres="99999.00" force="0.01" forceradius="0.01" explode="0" />
<material name="Skin" combustion="1.00" maxtemp="1.00" burntime="1.00" chargetime="1.00" cooling="0.00" heatres="150.00" force="0.01" forceradius="0.01" explode="0" />
<material name="Tank" combustion="2500.00" maxtemp="50000.00" burntime="1.00" chargetime="1.00" cooling="100.00" heatres="50.00" force="2000.00" forceradius="500.00" explode="1" />
</Materials>
)";

// A fire child as these tests write one: ID, place in the model, inner and outer radius, material,
// name and whether it is an Inhouse Fire.
struct TestFire {
    std::int32_t id;
    std::array<float, 3> at;
    float inner, outer;
    std::string material;
    std::string name = "FireObject";
    bool inhouse = false;
};

// A prototype file with fire children under Children, integer attributes and a Material on its
// root, as the installed prototypes hold them.
std::string fire_file(std::string_view logical, const std::vector<TestFire>& fires, const std::vector<std::pair<std::string, std::int32_t>>& attributes = {},
                      std::string_view material = {}) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    const auto open = [&](std::string_view name, std::uint32_t children) {
        u32(1);
        text(name);
        u32(children);
    };
    const auto integer = [&](std::string_view name, std::int32_t value) {
        text(name);
        u32(1);
        u32(static_cast<std::uint32_t>(value));
    };
    const auto real = [&](std::string_view name, float value) {
        text(name);
        u32(2);
        u32(std::bit_cast<std::uint32_t>(value));
    };
    const auto string = [&](std::string_view name, std::string_view value) {
        text(name);
        u32(4);
        text(value);
    };
    text(logical);
    u32(1);
    open("Prototype", fires.empty() ? 0 : 1);
    if (!fires.empty()) {
        open("Children", static_cast<std::uint32_t>(fires.size()));
        for (const TestFire& fire : fires) {
            open("FireChild", 0);
            u32(10);
            integer("ID", fire.id);
            string("Name", fire.name);
            real("PosX", fire.at[0]);
            real("PosY", fire.at[1]);
            real("PosZ", fire.at[2]);
            real("InnerRadius", fire.inner);
            real("OuterRadius", fire.outer);
            string("Material", fire.material);
            integer("Inhouse", fire.inhouse ? 1 : 0);
            integer("Unlink", 0);
        }
        u32(0);
    }
    u32(static_cast<std::uint32_t>(attributes.size() + (material.empty() ? 0 : 1)));
    for (const auto& [name, value] : attributes) integer(name, value);
    if (!material.empty()) string("Material", material);
    return out;
}

// Written for these tests: setting objects burning and putting them out, asking about them,
// spraying and cooling, joining a hose, and a mission that hears of fires.
constexpr std::string_view fire_orders = R"(
bool gBurning;
int gStatus;
int gFires;
int gActive;
bool gDestroyed;
float gEnergy;
float gMaxEnergy;
int gHose;
int gHydrantHose;
bool gHydrant;
bool gInUse;
object Kindle : CommandScript { Kindle() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.Burn(); } };
object Douse : CommandScript { Douse() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.StopBurning(); } };
object KindleBadly : CommandScript { KindleBadly() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.Burn(); Caller->PushActionFly(ACTION_APPEND); } };
object Ask : CommandScript
{
	Ask() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		gBurning = o.IsBurning();
		gStatus = 0;
		if (o.GetBurningStatus() == OBS_HALFBURNED) gStatus = 1;
		if (o.GetBurningStatus() == OBS_FULLBURNED) gStatus = 2;
		gFires = o.GetNumFireChilds();
		gActive = o.GetNumActiveFireChilds();
	}
};
object AskVehicle : CommandScript
{
	AskVehicle() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); gDestroyed = v.IsDestroyed(); gEnergy = v.GetEnergy(); gMaxEnergy = v.GetMaxEnergy(); }
};
object Arm : CommandScript { Arm() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetEquipment(EQUIP_FIRE_EXTINGUISHER); } };
object ArmHose : CommandScript { ArmHose() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetEquipment(EQUIP_FIREHOSE); } };
object Spray : CommandScript
{
	Spray() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_EXTINGUISH_PERSON);
		Vector flame = Target->GetTargetPoint(Caller, TARGET_FLAME_EFFECT);
		Caller->PushActionTurnTo(ACTION_APPEND, flame);
		Caller->PushActionExtinguish(ACTION_APPEND, Target, 25.f);
	}
};
object SprayHere : CommandScript { SprayHere() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionExtinguish(ACTION_NEWLIST, Target, 25.f); } };
object Chill : CommandScript { Chill() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionCool(ACTION_NEWLIST, Target); } };
object Hook : CommandScript
{
	Hook() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_FREE_CONNECTOR);
		Caller->PushActionUseEquipment(ACTION_APPEND, Target, childID, 1.f);
	}
};
object AskHose : CommandScript
{
	AskHose() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject h(Target);
		gHose = Caller->GetFirehoseID();
		gHydrantHose = h.GetFirehoseID();
		gHydrant = h.IsHydrant();
		gInUse = h.IsHydrantInUse();
	}
};
object Walk : CommandScript { Walk() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, Vector(-2000, 0, -782), false); } };
)";

constexpr std::string_view fire_mission = R"(
object FireWatch : MissionScript
{
	FireWatch() {}
	bool OnStartBurning(GameObject *Obj) { return true; }
	bool OnStopBurning(GameObject *Obj) { return true; }
	bool OnExplode(GameObject *Obj) { return true; }
};
)";

// A content root with the materials, the prototypes the fire yards place and the scripts above.
void prepare_fire(const Root& root) {
    root.write("Game/Command/fire.script", fire_orders);
    root.write("Game/Mission/firewatch.script", fire_mission);
    put(root, "Specs/materials.xml", fire_materials);
    put(root, "Prototypes/brazier.e4p", fire_file("mod:Prototypes/brazier.e4p", {{1, {0, 0, 0}, 100, 300, "Brazier"}}));
    for (const std::string material : {"Damp", "Dry", "Straw", "Oak", "Slate"}) {
        std::string name = material;
        name[0] = static_cast<char>(name[0] - 'A' + 'a');
        put(root, "Prototypes/" + name + ".e4p", fire_file("mod:Prototypes/" + name + ".e4p", {{7, {0, 0, 40}, 50, 250, material}}));
    }
    // A shed of two fire objects, one at each end, which heat each other.
    put(root, "Prototypes/shed.e4p", fire_file("mod:Prototypes/shed.e4p", {{11, {-60, 0, 0}, 50, 260, "Straw"}, {12, {60, 0, 0}, 50, 260, "Oak"}}));
    put(root, "Prototypes/bystander.e4p", fire_file("mod:Prototypes/bystander.e4p", {}, {{"Role", 1}}, "Skin"));
    put(root, "Prototypes/firefighter.e4p", fire_file("mod:Prototypes/firefighter.e4p", {}, {{"Role", 2}}, "Skin"));
    put(root, "Prototypes/tanker.e4p", fire_file("mod:Prototypes/tanker.e4p", {}, {{"TaskType", 0}}, "Tank"));
    put(root, "Prototypes/hydrant02.e4p", fire_file("mod:Prototypes/hydrant02.e4p", {}));
}

// A flat yard at z -782 with objects of the given kinds and prototypes along x, IDs from 801.
struct OnYard {
    std::uint32_t type;
    std::string name, prototype;
    float x, y = 0;
    std::vector<std::int32_t> burning = {};
};
content::E4mMap fire_yard(const std::vector<OnYard>& placed) {
    content::E4mMap map;
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    std::uint32_t id = 801;
    for (const OnYard& object : placed) {
        content::E4mObject record{};
        record.type = object.type;
        record.id = id++;
        record.name = object.name;
        record.prototype = "mod:Prototypes/" + object.prototype + ".e4p";
        record.position = {object.x, object.y, -782};
        record.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        record.burning = object.burning;
        if (object.type == 16) {
            record.commands = {"Arm", "ArmHose", "Spray", "SprayHere", "Chill", "Hook", "AskHose", "Walk"};
        } else {
            record.commands = {"Kindle", "Douse", "KindleBadly", "Ask", "AskVehicle"};
        }
        map.objects.push_back(std::move(record));
    }
    return map;
}

// The trace lines of what fire does and what the mission hears of it.
std::vector<std::string> fire_lines(const game::World& world) {
    std::vector<std::string> lines;
    for (const std::string& line : world.trace) {
        const std::string_view text = std::string_view(line).substr(line.find(' ') + 1);
        if (text.find(" refused: ") != std::string_view::npos) continue;
        for (const char* start : {"ignite ", "burn out ", "extinguish ", "explode ", "destroy ", "injure ", "die ", "hose ", "enter FireWatch::On"}) {
            if (!text.starts_with(start)) continue;
            lines.push_back(line);
            break;
        }
    }
    return lines;
}
}

// world.hpp (fire_step) says which of the fire rules are the original's. A brazier lit at 1 s heats
// from 1.100: it ignites at temperature 0 and its charge time of 0 takes it to 200 at the next
// step, after the step has taken its sources.
TEST_CASE("Heat lights straw, spares oak below its resistance and a person beside the fire, destroys a vehicle, and the mission hears of each") {
    const Root root("openem4-game-fire");
    prepare_fire(root);
    game::Session session({root.path},
                          fire_yard({{2, "brazier", "brazier", 0}, {2, "straw", "straw", 150}, {2, "oak", "oak", 350}, {2, "slate", "slate", 450}, {2, "dry", "dry", 650},
                                     {8, "tanker", "tanker", 0, 40}, {16, "bystander", "bystander", 50, 60}}),
                          "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/firewatch.script");
    const game::World& world = session.world();
    CHECK(world.trace[1] == "0.000 fire: 8 materials; 5 fire objects on 5 objects, 0 burning; 0 fire objects of the map");
    session.issue("Kindle", "brazier", "brazier", 1000);
    session.run_until(60000);
    REQUIRE_FALSE(session.failed());
    // The straw's fire is 155.24 from the brazier's, 40 below it, and reaches 50 of that itself, so
    // it feels (1 - 105.24 / 300) squared of the brazier's 200, 84.3 a second, and cools by 20: 500
    // in 156 steps. The bystander, 78 from the brazier, is left alone. The tanker, 40 away, feels
    // 150.2 and cools by 100: 2,500 in 996 steps. Oak feels its resistance, 40, from the straw for
    // too short a time; slate and dry wood feel nothing.
    CHECK(fire_lines(world) == std::vector<std::string>{
              "1.000 ignite #801 'brazier' fire 1 (Brazier): Burn",
              "1.000 enter FireWatch::OnStartBurning(#801 'brazier') [load 2]",
              "8.850 ignite #802 'straw' fire 7 (Straw): heat",
              "8.850 enter FireWatch::OnStartBurning(#802 'straw') [load 2]",
              "50.850 destroy #806 'tanker': its material Tank reached combustion 2500.00; the explosion is not simulated",
              "50.850 enter FireWatch::OnExplode(#806 'tanker') [load 2]",
              "58.050 burn out #802 'straw' fire 7 (Straw)",
              "58.050 enter FireWatch::OnStopBurning(#802 'straw') [load 2]",
          });
    issue_now(session, "Ask", "straw", "straw");
    std::string capture = session.capture();
    CHECK(global(capture, "gBurning") == "gBurning = false");
    CHECK(global(capture, "gStatus") == "gStatus = int 2");
    CHECK(global(capture, "gActive") == "gActive = int 0");
    issue_now(session, "Ask", "oak", "oak");
    capture = session.capture();
    CHECK(global(capture, "gStatus") == "gStatus = int 0");
    CHECK(global(capture, "gFires") == "gFires = int 1");
    CHECK(global(capture, "gActive") == "gActive = int 1");
    issue_now(session, "AskVehicle", "tanker", "tanker");
    capture = session.capture();
    CHECK(global(capture, "gDestroyed") == "gDestroyed = true");
    CHECK(global(capture, "gEnergy") == "gEnergy = float 00000000");
    CHECK(global(capture, "gMaxEnergy") == "gMaxEnergy = float 459c4000");
    CHECK(capture.find("'tanker' 'mod:Prototypes/tanker.e4p' at 00000000 42200000 c4438000 energy 00000000 max 459c4000 destroyed commands") != std::string::npos);
    CHECK(capture.find("  fire 7 energy 00000000 temperature 00000000 fuel 00000000 out\n") != std::string::npos);
    CHECK(capture.find("  condition injured") == std::string::npos);
}

namespace {
// The brazier lit for 20 s in all, at once or in four bursts of 5 s with pauses of 5 s, with damp and
// dry wood 300 from it on either side, too far apart to heat each other, and with or without a
// firefighter cooling each with an extinguisher from 300 away. Plays it everywhere (serially, on 0, 1,
// 2 and all workers, at each frame rate and speed) and returns the lines of ignitions, the same in
// every run with the capture at the end.
std::vector<std::string> exposure(const Root& root, bool bursts, bool water) {
    std::vector<OnYard> yard{{2, "brazier", "kiln", 0}, {2, "damp", "damp", 300}, {2, "dry", "dry", -300}};
    if (water) {
        yard.push_back({16, "left", "firefighter", 300, 300});
        yard.push_back({16, "right", "firefighter", -300, 300});
    }
    using Span = std::pair<std::int64_t, std::int64_t>;
    const std::vector<Span> lit = bursts ? std::vector<Span>{{1000, 6050}, {11000, 16050}, {21000, 26050}, {31000, 36050}} : std::vector<Span>{{1000, 21050}};
    return everywhere([&](jobs::Scheduler* jobs, const Drive& drive) {
        game::Session session({root.path}, fire_yard(yard), "yard", jobs);
        session.load_commands();
        if (water) {
            session.issue("Arm", "left", 0, 0, 500);
            session.issue("Arm", "right", 0, 0, 500);
            session.issue("Chill", "left", "damp", 600);
            session.issue("Chill", "right", "dry", 600);
        }
        for (const auto& [on, off] : lit) {
            session.issue("Kindle", "brazier", "brazier", on);
            session.issue("Douse", "brazier", "brazier", off);
        }
        drive.to(session, 60000);
        REQUIRE_FALSE(session.failed());
        std::vector<std::string> ignitions;
        for (const std::string& line : session.world().trace) {
            if (line.find(" ignite ") != std::string::npos && line.find("'brazier'") == std::string::npos) ignitions.push_back(line);
        }
        ignitions.push_back(session.capture());
        return ignitions;
    });
}
}

// Intermittent heating and continuous exposure, as the third probe run compared them: dry wood
// lit after the same time in the heat either way, and damp wood, which cooled while it was heated
// too, not at all. Both feel 167.8 a second here, of which damp wood keeps 67.8, too little to
// gather its combustion of 3,000 in 20 s; dry wood has it after 358 steps, in the fourth burst's
// 58th. Water keeps both from receiving anything.
TEST_CASE("Dry wood lights after as much heat in bursts as in one go, damp wood cools too fast to light, and water keeps both from lighting") {
    const Root root("openem4-game-fire-exposure");
    prepare_fire(root);
    put(root, "Prototypes/kiln.e4p", fire_file("mod:Prototypes/kiln.e4p", {{1, {0, 0, 0}, 100, 3000, "Brazier"}}));
    const auto ignitions = [&](bool bursts, bool water) {
        std::vector<std::string> lines = exposure(root, bursts, water);
        lines.pop_back();
        return lines;
    };
    CHECK(ignitions(false, false) == std::vector<std::string>{"18.950 ignite #803 'dry' fire 7 (Dry): heat"});
    CHECK(ignitions(true, false) == std::vector<std::string>{"33.950 ignite #803 'dry' fire 7 (Dry): heat"});
    CHECK(ignitions(false, true).empty());
    CHECK(ignitions(true, true).empty());
}

// A row of materials and spacings: straw catches from the brazier, the shed's straw end from the
// straw, the shed's oak end from its straw end, dry wood from the oak; damp wood, slate and the far
// dry wood stay as they were. The same ticks at any speed, frame rate and worker count.
TEST_CASE("A fire spreads along a row of materials in the same order at the same ticks serially and on any number of workers, at any frame rate") {
    const Root root("openem4-game-fire-row");
    prepare_fire(root);
    const content::E4mMap map = fire_yard({{2, "brazier", "brazier", 0}, {2, "straw", "straw", 200}, {2, "shed", "shed", 450}, {2, "dry", "dry", 720},
                                           {2, "slate", "slate", 900}, {2, "damp", "damp", 1050}, {2, "far", "dry", 1500}});
    const std::vector<std::string> record = everywhere([&](jobs::Scheduler* jobs, const Drive& drive) {
        game::Session session({root.path}, map, "yard", jobs);
        session.load_commands();
        session.issue("Kindle", "brazier", "brazier", 1000);
        drive.to(session, 240000);
        std::vector<std::string> lines = fire_lines(session.world());
        lines.push_back(session.capture());
        return lines;
    });
    std::vector<std::string> ignitions;
    for (const std::string& line : record) {
        if (line.find(" ignite ") != std::string::npos || line.find(" burn out ") != std::string::npos) ignitions.push_back(line);
    }
    CHECK(ignitions == std::vector<std::string>{
              "1.000 ignite #801 'brazier' fire 1 (Brazier): Burn",
              "19.350 ignite #802 'straw' fire 7 (Straw): heat",
              "47.100 ignite #803 'shed' fire 11 (Straw): heat",
              "68.550 burn out #802 'straw' fire 7 (Straw)",
              "83.950 ignite #803 'shed' fire 12 (Oak): heat",
              "96.300 burn out #803 'shed' fire 11 (Straw)",
              "150.600 ignite #804 'dry' fire 7 (Dry): heat",
              "185.800 burn out #803 'shed' fire 12 (Oak)",
              "212.850 burn out #804 'dry' fire 7 (Dry)",
          });
    // Burnt, half burnt or untouched: the straw, the shed and the near dry wood are out; slate,
    // damp wood 330 beyond the dry wood and dry wood 1,500 out hold no heat.
    const std::string& capture = record.back();
    CHECK(capture.find("'slate' 'mod:Prototypes/slate.e4p' at 44610000 00000000 c4438000 commands") != std::string::npos);
    CHECK(capture.find("  fire 12 energy 00000000 temperature 00000000 fuel 00000000 out\n") != std::string::npos);
    CHECK(capture.find("  fire 11 energy 00000000 temperature 00000000 fuel 00000000 out\n") != std::string::npos);
    CHECK(capture.find("energy 00000000 temperature 00000000 fuel 00000000 out\n") != std::string::npos);
}

// Water from an extinguisher lowers a burning fire by 25 a second and puts it out; heat from the
// brazier then lights it again. Ordered away half-way, the firefighter leaves it to charge back.
TEST_CASE("A firefighter walks to a burning object, turns to the flame and puts it out, heat lights it again, and one ordered away leaves it burning") {
    const Root root("openem4-game-fire-water");
    prepare_fire(root);
    const auto play = [&](bool interrupted) {
        game::Session session({root.path}, fire_yard({{2, "brazier", "brazier", 0}, {2, "straw", "straw", 150}, {16, "crew", "firefighter", 0, 600}}), "yard");
        session.load_commands();
        session.issue("Arm", "crew", 0, 0, 500);
        session.issue("Kindle", "brazier", "brazier", 1000);
        session.issue("Spray", "crew", "straw", 25000);
        if (interrupted) session.issue("Walk", "crew", 0, 0, 30000);
        session.run_until(60000);
        REQUIRE_FALSE(session.failed());
        std::vector<std::string> lines;
        for (const std::string& line : session.world().trace) {
            if (line.find("'crew' action") != std::string::npos || line.find("'straw' fire") != std::string::npos) lines.push_back(line);
        }
        return lines;
    };
    // The crew stands half way between the straw's radii, 150 from it, toward where it came from.
    // The straw, still charging, loses 25 a second; once out, the brazier lights it again as it
    // did first, and it burns on.
    CHECK(play(false) == std::vector<std::string>{
              "8.850 ignite #802 'straw' fire 7 (Straw): heat",
              "25.000 push #803 'crew' action 1 move to #802 'straw' to spray flag false newlist queue [1]",
              "25.000 push #803 'crew' action 2 turn to (150.00, 0.00, -742.00) append queue [1 2]",
              "25.000 push #803 'crew' action 3 extinguish #802 'straw' with 25.00 a second append queue [1 2 3]",
              "25.050 start #803 'crew' action 1 move from (0.00, 600.00, -782.00) to (113.62, 145.52, -782.00)",
              "29.750 finish #803 'crew' action 1 move at (113.62, 145.52, -782.00)",
              "29.800 start #803 'crew' action 2 turn to (150.00, 0.00, -742.00)",
              "29.850 start #803 'crew' action 3 extinguish #802 'straw' with 25.00 a second",
              "41.800 extinguish #802 'straw' fire 7 (Straw) by water, with 55.59% left to burn",
              "41.850 stop #803 'crew' action 3: nothing of #802 'straw' within 400.00 of #803 'crew' burns",
              "41.850 finish #803 'crew' action 3 extinguish",
              "49.600 ignite #802 'straw' fire 7 (Straw): heat",
          });
    const std::vector<std::string> interrupted = play(true);
    CHECK(with_word(interrupted, "30.000 remove #803 'crew' action 3 extinguish: aborted at (113.62, 145.52, -782.00)").size() == 1);
    CHECK(with_word(interrupted, " burn out #802 'straw' fire 7 (Straw)").size() == 1);
    CHECK(with_word(interrupted, " extinguish #802 'straw' fire 7").empty());
}

TEST_CASE("A hose joined to a hydrant gives both one number, puts out a fire, and comes off when the hydrant goes") {
    const Root root("openem4-game-fire-hose");
    prepare_fire(root);
    game::Session session({root.path}, fire_yard({{2, "brazier", "brazier", 0}, {2, "straw", "straw", 150}, {2, "hydrant", "hydrant02", 400, 400}, {16, "crew", "firefighter", 0, 600}}), "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("ArmHose", "crew", 0, 0, 500);
    session.issue("SprayHere", "crew", "straw", 900);
    session.issue("Hook", "crew", "hydrant", 1000);
    session.issue("Kindle", "brazier", "brazier", 1000);
    session.issue("AskHose", "crew", "hydrant", 10000);
    session.issue("Spray", "crew", "straw", 10000);
    session.run_until(40000);
    REQUIRE_FALSE(session.failed());
    const std::string capture = session.capture();
    CHECK(global(capture, "gHose") == "gHose = int 1");
    CHECK(global(capture, "gHydrantHose") == "gHydrantHose = int 1");
    CHECK(global(capture, "gHydrant") == "gHydrant = true");
    CHECK(global(capture, "gInUse") == "gInUse = true");
    // Before the hose is joined the spray is refused; joined, it puts the straw out, and the
    // brazier lights it again.
    CHECK(with_word(world.trace, "0.950 extinguish #802 'straw' by #804 'crew' refused: #804 'crew''s hose is joined to no hydrant").size() == 1);
    CHECK(fire_lines(world) == std::vector<std::string>{
              "1.000 ignite #801 'brazier' fire 1 (Brazier): Burn",
              "6.200 hose 1 joins #804 'crew' to #803 'hydrant' (action 3)",
              "8.850 ignite #802 'straw' fire 7 (Straw): heat",
              "16.500 extinguish #802 'straw' fire 7 (Straw) by water, with 97.25% left to burn",
              "24.300 ignite #802 'straw' fire 7 (Straw): heat",
          });
    game::remove_object(session.world(), session.find_object("hydrant"));
    CHECK(world.trace.back() == "40.000 hose 1 off #803 'hydrant': it was deleted");
    CHECK(session.capture().find(" hose ") == std::string::npos);
}

TEST_CASE("A fire the map sets burning burns from the start unheard by the mission; a burning object deleted gives no more heat; a fire a failed callback lit goes on burning") {
    const Root root("openem4-game-fire-kept");
    prepare_fire(root);
    game::Session session({root.path}, fire_yard({{2, "brazier", "brazier", 0, 0, {1}}, {2, "dry", "dry", 100}, {2, "straw", "straw", -500}}), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/firewatch.script");
    const game::World& world = session.world();
    CHECK(world.trace[1] == "0.000 ignite #801 'brazier' fire 1 (Brazier): the map");
    session.run_until(5000);
    CHECK(session.capture().find("  fire 1 energy 00000000 temperature 43480000 fuel 3f7eb852 burning\n") != std::string::npos);
    issue_now(session, "KindleBadly", "straw", "straw");
    CHECK(session.failed());
    game::remove_object(session.world(), session.find_object("brazier"));
    session.run_until(30000);
    // The dry wood got 6.52 a step from 0.100 until the brazier went, and keeps it without lighting.
    CHECK(fire_lines(world) == std::vector<std::string>{
              "0.000 ignite #801 'brazier' fire 1 (Brazier): the map",
              "5.000 ignite #803 'straw' fire 7 (Straw): Burn",
              "5.000 enter FireWatch::OnStartBurning(#803 'straw') [load 2]",
          });
    const std::string capture = session.capture();
    const std::size_t dry = capture.find("  fire 7 energy ");
    REQUIRE(dry != std::string::npos);
    CHECK(capture.substr(dry, capture.find('\n', dry) - dry) == "  fire 7 energy 44217230 temperature 00000000 fuel 3f800000");
}

namespace {
// Written for these tests: what scripts do to single fire objects, the map's own among them, and
// to vehicles and persons, and a mission that hears of objects fully burnt.
constexpr std::string_view fire_object_orders = R"(
bool gValid;
bool gNamed;
int gOil;
int gActors;
bool gOilBurning;
float gX;
float gY;
float gMax;
int gBurningHouses;
int gBurningObjects;
int gBurntHouses;
int gBurntObjects;
int gBurntVehicles;
int gListBurning;
bool gInside;
bool gOutside;
bool gDestroyed;
bool gInjured;
bool gDead;
object SwitchOff : CommandScript
{
	SwitchOff() { SetValidTargets(ACTOR_OBJECT | ACTOR_HOUSE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		FireObject f = o.GetFireChild("burning");
		f.SetActive(false);
		gNamed = f.IsValid();
		gValid = o.GetFireChild("nothing").IsValid();
	}
};
object SwitchOn : CommandScript { SwitchOn() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.GetFireChild("Burning").SetActive(true); } };
object LightSecond : CommandScript
{
	LightSecond() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		FireObject f = o.GetFireChild(1);
		f.Burn();
		gMax = f.GetMaxMaterialTemperature();
		f.SetTemperature(f.GetMaxMaterialTemperature());
	}
};
object RestartFirst : CommandScript { RestartFirst() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); FireObject f = o.GetFireChild(0); f.Restart(); } };
object LightOil : CommandScript
{
	LightOil() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		FireObjectList l("Oil");
		gOil = l.GetNumFireObjects();
		FireObject f = *l.GetFireObject(0);
		f.Burn();
		f.SetTemperature(5000.f);
	}
};
object FindOil : CommandScript
{
	FindOil() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		ActorList a("OIL");
		gActors = a.GetNumActors();
		FireObject f(a.GetActor(0));
		gOilBurning = f.IsBurning();
		Vector p = f.GetPosition();
		gX = p.x;
		gY = p.y;
	}
};
object SwitchBadly : CommandScript
{
	SwitchBadly() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		o.GetFireChild(0).SetActive(false);
		o.GetFireChild(1).Restart();
		FireObjectList l("oil");
		FireObject f = *l.GetFireObject(0);
		f.SetTemperature(10.f);
		f.Restart();
		Caller->PushActionFly(ACTION_APPEND);
	}
};
object LightInside : CommandScript { LightInside() { SetValidTargets(ACTOR_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetFireObjectBurning("Inside"); } };
object LightNothing : CommandScript { LightNothing() { SetValidTargets(ACTOR_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetFireObjectBurning("Cellar"); } };
object AskWhere : CommandScript { AskWhere() { SetValidTargets(ACTOR_HOUSE | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); gInside = o.IsBurningInside(); gOutside = o.IsBurningOutside(); } };
object Count : CommandScript
{
	Count() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT | ACTOR_HOUSE | ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		gBurningHouses = Mission::GetCounter("Burning Houses");
		gBurningObjects = Mission::GetCounter("Burning Objects");
		gBurntHouses = Mission::GetCounter("Burnt Houses");
		gBurntObjects = Mission::GetCounter("Burnt Objects");
		gBurntVehicles = Mission::GetCounter("Burnt Vehicles");
		GameObjectList l = Game::GetSelectedGameObjects();
		gListBurning = l.GetNumBurningObjects();
	}
};
object CountSmoke : CommandScript { CountSmoke() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gBurntObjects = Mission::GetCounter("Smoking Houses"); } };
object InArea : CommandScript { InArea() { SetValidTargets(ACTOR_FLOOR | ACTOR_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gInside = Game::IsBurningObjectInVirtualObject("yard"); gOutside = Game::IsBurningObjectInVirtualObject("Elsewhere"); } };
object Wreck : CommandScript { Wreck() { SetValidTargets(ACTOR_VEHICLE | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.Explode(); } };
object Smash : CommandScript { Smash() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.Destroy(); gDestroyed = v.IsDestroyed(); } };
object Dent : CommandScript { Dent() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.Damage(v.GetMaxEnergy() * 0.34f); gDestroyed = v.IsDestroyed(); } };
object Drain : CommandScript { Drain() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.SetEnergy(v.GetEnergy()); v.SetEnergy(0.f); gDestroyed = v.IsDestroyed(); } };
object Overfill : CommandScript { Overfill() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.SetEnergy(v.GetMaxEnergy() + 1.f); } };
object Shoot : CommandScript { Shoot() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Injure(INJUREREASON_SHOT); gInjured = p.IsInjured(); } };
object Fall : CommandScript { Fall() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Injure(INJUREREASON_ENERGY, false); } };
object Crush : CommandScript { Crush() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Injure(INJUREREASON_ENERGY, 250.0f); } };
object Bruise : CommandScript { Bruise() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Hurt(INJUREREASON_ENERGY, p.GetMaxHealth() * 0.34f); gInjured = p.IsInjured(); } };
object Slay : CommandScript { Slay() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Kill(); gDead = p.IsDead(); } };
object Shield : CommandScript { Shield() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.SetResistance(INJUREREASON_FIRE, 300.f); } };
object FaceNorth : CommandScript { FaceNorth() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vector at = Caller->GetPosition(); Caller->PushActionTurnTo(ACTION_NEWLIST, Vector(at.x, at.y + 500.f, at.z)); } };
object FindTank : CommandScript
{
	FindTank() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		Vector p = o.GetFireChild("tank").GetPosition();
		gX = p.x;
		gY = p.y;
	}
};
)";

constexpr std::string_view fullburn_mission = R"(
int gFull;
object FireLog : MissionScript
{
	FireLog() {}
	bool OnStartBurning(GameObject *Obj) { return true; }
	bool OnStopBurning(GameObject *Obj) { return true; }
	void OnObjectFullburned(GameObject *Obj) { gFull = Obj->GetID(); }
};
)";

// The fire materials, Blast besides, which explodes, and the prototypes these tests place: a pipe
// of two fire objects named as mission 12's are, a hut with an Inhouse Fire and one outside, and a
// van whose fire object stands 100 ahead of it.
void prepare_fire_objects(const Root& root) {
    prepare_fire(root);
    root.write("Game/Command/fireobjects.script", fire_object_orders);
    root.write("Game/Mission/firelog.script", fullburn_mission);
    std::string materials(fire_materials);
    materials.insert(materials.find("</Materials>"),
                     "<material name=\"Blast\" combustion=\"50.00\" maxtemp=\"900.00\" burntime=\"1.00\" chargetime=\"1.00\" cooling=\"0.00\" heatres=\"0.00\" force=\"300.00\" "
                     "forceradius=\"200.00\" explode=\"1\" />\n");
    put(root, "Specs/materials.xml", materials);
    put(root, "Prototypes/pipe.e4p", fire_file("mod:Prototypes/pipe.e4p", {{21, {-100, 0, 0}, 10, 50, "Straw", "Exploding"}, {22, {100, 0, 0}, 10, 50, "Straw", "Burning"}}));
    put(root, "Prototypes/bomb.e4p", fire_file("mod:Prototypes/bomb.e4p", {{23, {0, 0, 0}, 10, 50, "Blast", "Charge"}, {24, {0, 0, 0}, 10, 50, "Straw", "Wick"}}));
    put(root, "Prototypes/hut.e4p", fire_file("mod:Prototypes/hut.e4p", {{31, {0, 0, 0}, 10, 50, "Straw", "Inside", true}, {32, {0, 100, 0}, 10, 50, "Dry", "Roof"}}));
    put(root, "Prototypes/van.e4p", fire_file("mod:Prototypes/van.e4p", {{41, {100, 0, 0}, 10, 50, "Straw", "Tank"}}, {{"TaskType", 7}}, "Tank"));
}

// A map fire object as the map places one alone.
content::E4mFireObject loose_fire(std::uint32_t id, std::string name, std::array<float, 3> at) {
    return content::E4mFireObject{id, std::move(name), at, "Straw", 10, 50};
}
}

// The tests pin what world.hpp states. Straw burns 40 s at its maximum temperature and slower in the
// 10 s it takes to reach it; one set to its maximum burns out sooner. A fire object switched off neither burns nor counts as
// active, one restarted can burn again, and the map's own fire objects are reached by name.
TEST_CASE("Scripts reach an object's fire objects by index and by name and the map's by name, switch them off and on, set their temperature and restart them, and a failed callback keeps each") {
    const Root root("openem4-game-fire-objects");
    prepare_fire_objects(root);
    content::E4mMap map = fire_yard({{2, "pipe", "pipe", 0}, {2, "far", "slate", 3000}});
    map.fire_objects.push_back(loose_fire(901, "oil", {0, 1000, -782}));
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/firelog.script");
    const game::World& world = session.world();
    issue_now(session, "SwitchOff", "pipe", "pipe");
    std::string capture = session.capture();
    CHECK(global(capture, "gNamed") == "gNamed = true");
    CHECK(global(capture, "gValid") == "gValid = false");
    CHECK(with_word(world.trace, "0.000 switch #801 'pipe' fire 22 (Straw) off").size() == 1);
    CHECK(capture.find("  fire 22 energy 00000000 temperature 00000000 fuel 3f800000 off\n") != std::string::npos);
    session.issue("Kindle", "pipe", "pipe", 1000);
    session.issue("Ask", "pipe", "pipe", 1000);
    session.issue("LightSecond", "pipe", "pipe", 2000);
    session.issue("SwitchOn", "pipe", "pipe", 3000);
    session.issue("LightSecond", "pipe", "pipe", 3000);
    session.issue("LightOil", "far", "far", 4000);
    session.issue("FindOil", "far", "far", 5000);
    session.run_until(5000);
    REQUIRE_FALSE(session.failed());
    capture = session.capture();
    CHECK(global(capture, "gActive") == "gActive = int 1");
    CHECK(global(capture, "gMax") == "gMax = float 43960000");
    CHECK(global(capture, "gOil") == "gOil = int 1");
    CHECK(global(capture, "gActors") == "gActors = int 1");
    CHECK(global(capture, "gOilBurning") == "gOilBurning = true");
    CHECK(global(capture, "gX") == "gX = float 00000000");
    CHECK(global(capture, "gY") == "gY = float 447a0000");
    CHECK(with_word(world.trace, "2.000 Burn #801 'pipe' fire 22 (Straw): it is switched off").size() == 1);
    CHECK(with_word(world.trace, "2.000 temperature of #801 'pipe' fire 22 (Straw) not set to 300.00: it does not burn").size() == 1);
    CHECK(with_word(world.trace, "3.000 temperature of #801 'pipe' fire 22 (Straw) set to 300.00").size() == 1);
    CHECK(with_word(world.trace, "4.000 temperature of fire object 901 'oil' (Straw) set to 300.00, its material's maximum").size() == 1);
    session.issue("RestartFirst", "pipe", "pipe", 60000);
    session.issue("Ask", "pipe", "pipe", 60000);
    session.run_until(60000);
    // Both burnt out, the pipe is fully burnt and the mission hears of it once; restarted, its first
    // fire object can burn again and the pipe is half burnt.
    CHECK(fire_lines(world) == std::vector<std::string>{
              "1.000 ignite #801 'pipe' fire 21 (Straw): Burn",
              "3.000 ignite #801 'pipe' fire 22 (Straw): Burn",
              "4.000 ignite fire object 901 'oil' (Straw): Burn",
              "43.000 burn out #801 'pipe' fire 22 (Straw)",
              "44.000 burn out fire object 901 'oil' (Straw)",
              "51.000 burn out #801 'pipe' fire 21 (Straw)",
          });
    CHECK(with_word(world.trace, "51.000 enter FireLog::OnObjectFullburned(#801 'pipe') [load 3]").size() == 1);
    CHECK(with_word(world.trace, "enter FireLog::OnObjectFullburned").size() == 1);
    capture = session.capture();
    CHECK(global(capture, "gFull") == "gFull = int 801");
    CHECK(global(capture, "gStatus") == "gStatus = int 1");
    CHECK(global(capture, "gActive") == "gActive = int 1");
    CHECK(capture.find("  fire 21 energy") == std::string::npos);
    session.issue("Kindle", "pipe", "pipe", 61000);
    session.run_until(62000);
    CHECK(with_word(world.trace, "61.000 ignite #801 'pipe' fire 21 (Straw): Burn").size() == 1);
    const std::size_t lines = world.trace.size();
    issue_now(session, "SwitchBadly", "pipe", "pipe");
    CHECK(with_word(lines_from(world, lines), "switch #801 'pipe' fire 21 (Straw) off, which puts it out").size() == 1);
    CHECK(with_word(lines_from(world, lines), "restart fire object 901 'oil' (Straw)").size() == 1);
    CHECK(session.capture().find("  fire 21 energy 00000000 temperature 00000000 fuel 3f7fd4fe off, to burn again\n") != std::string::npos);
}

TEST_CASE("Counters count burning and burnt houses, objects and vehicles; a list counts its burning objects; a house tells its fire inside from its fire outside") {
    const Root root("openem4-game-fire-counters");
    prepare_fire_objects(root);
    content::E4mMap map = fire_yard({{4, "hut", "hut", 0}, {2, "pipe", "pipe", 1000}, {8, "van", "van", 3000}, {2, "far", "slate", 6000}});
    content::E4mVirtualObject yard{};
    yard.name = "Yard";
    yard.terrain = "Freely accessible";
    yard.height = 512;
    yard.points = {{-200, -200, -782}, {200, -200, -782}, {200, 200, -782}, {-200, 200, -782}};
    yard.closed = true;
    map.virtual_objects.push_back(yard);
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.select({"van"}, 0);
    session.issue("LightInside", "hut", "hut", 1000);
    session.issue("AskWhere", "hut", "hut", 1000);
    session.issue("Count", "far", "far", 1000);
    session.issue("InArea", "far", "far", 1000);
    session.run_until(1000);
    REQUIRE_FALSE(session.failed());
    std::string capture = session.capture();
    CHECK(global(capture, "gInside") == "gInside = true");
    CHECK(global(capture, "gOutside") == "gOutside = false");
    CHECK(global(capture, "gBurningHouses") == "gBurningHouses = int 1");
    CHECK(global(capture, "gBurningObjects") == "gBurningObjects = int 0");
    CHECK(global(capture, "gListBurning") == "gListBurning = int 0");
    session.issue("Kindle", "pipe", "pipe", 2000);
    session.issue("Kindle", "van", "van", 2000);
    session.issue("Wreck", "van", "van", 2000);
    session.issue("AskWhere", "hut", "pipe", 2000);
    session.issue("Count", "far", "far", 2000);
    session.run_until(2000);
    capture = session.capture();
    CHECK(global(capture, "gInside") == "gInside = false");
    CHECK(global(capture, "gOutside") == "gOutside = true");
    CHECK(global(capture, "gBurningObjects") == "gBurningObjects = int 1");
    CHECK(global(capture, "gBurntVehicles") == "gBurntVehicles = int 1");
    CHECK(global(capture, "gListBurning") == "gListBurning = int 1");
    CHECK(global(capture, "gBurntObjects") == "gBurntObjects = int 0");
    // Straw is out 50 s after it was lit; the hut's roof, dry wood 100 from its inside fire, does not
    // catch.
    session.issue("Count", "far", "far", 55000);
    session.issue("InArea", "far", "far", 55000);
    session.run_until(55000);
    capture = session.capture();
    CHECK(global(capture, "gBurntObjects") == "gBurntObjects = int 1");
    CHECK(global(capture, "gBurntHouses") == "gBurntHouses = int 0");
    CHECK(global(capture, "gBurningHouses") == "gBurningHouses = int 0");
    CHECK(global(capture, "gInside") == "gInside = false");
    const std::size_t lines = world.trace.size();
    // A name nothing counts reads 0, as on the original.
    issue_now(session, "CountSmoke", "far", "far");
    CHECK(global(session.capture(), "gBurntObjects") == "gBurntObjects = int 0");
    issue_now(session, "LightNothing", "hut", "hut");
    CHECK(with_word(lines_from(world, lines), "#801 'hut' has no fire child named 'Cellar'").size() == 1);
}

TEST_CASE("Explode, Destroy and Damage destroy vehicles, SetEnergy only sets it, Explode sets off what explodes in an object, Injure, Hurt and Kill harm persons, and a fire harms none") {
    const Root root("openem4-game-fire-harm");
    prepare_fire_objects(root);
    game::Session session({root.path},
                          fire_yard({{8, "one", "tanker", 0}, {8, "two", "tanker", 1000}, {8, "three", "tanker", 2000}, {8, "four", "tanker", 3000}, {2, "bomb", "bomb", 4000},
                                     {16, "shot", "bystander", 5000}, {16, "bruised", "bystander", 6000}, {16, "slain", "bystander", 7000}, {16, "fallen", "bystander", 8000},
                                     {2, "brazier", "brazier", 9000}, {16, "shielded", "bystander", 9050, 60}, {16, "bare", "bystander", 9050, -60}}),
                          "yard");
    session.load_commands();
    const game::World& world = session.world();
    for (const std::int64_t at : {1000, 2000, 3000}) session.issue("Dent", "one", "one", at);
    session.issue("Drain", "two", "two", 1000);
    session.issue("Smash", "three", "three", 1000);
    session.issue("Wreck", "four", "four", 1000);
    session.issue("Wreck", "bomb", "bomb", 1000);
    session.issue("Shoot", "shot", "shot", 1000);
    session.issue("Fall", "fallen", "fallen", 1000);
    for (const std::int64_t at : {1000, 2000, 3000}) session.issue("Bruise", "bruised", "bruised", at);
    session.issue("Slay", "slain", "slain", 1000);
    session.issue("Shield", "shielded", "shielded", 500);
    session.issue("Kindle", "brazier", "brazier", 1000);
    session.run_until(3000);
    REQUIRE_FALSE(session.failed());
    const auto has = [&](std::string_view line) { return with_word(world.trace, line).size() == 1; };
    CHECK(has("1.000 energy of #801 'one' 5000.00 to 3300.00 (Damage 1700.000)"));
    CHECK(has("3.000 energy of #801 'one' -100.00 to 0.00 (Damage 1700.000)") == false);
    CHECK(has("3.000 destroy #801 'one': no energy is left"));
    CHECK(has("1.000 energy of #802 'two' 5000.000 to 0.000 (SetEnergy)"));
    CHECK(with_word(world.trace, "destroy #802").empty());
    CHECK(has("1.000 destroy #803 'three': Destroy"));
    CHECK(has("1.000 explode #804 'four' (Explode): the blast is not simulated"));
    CHECK(has("1.000 destroy #804 'four': it exploded"));
    CHECK(has("1.000 explode #805 'bomb' fire 23 (Blast): it is out"));
    CHECK(has("1.000 injure #806 'shot' (Injure INJUREREASON_SHOT), losing 2.00 life a second"));
    CHECK(has("1.000 injure #809 'fallen' (Injure INJUREREASON_ENERGY, false), losing 2.00 life a second"));
    CHECK(has("2.000 hurt #807 'bruised' by 340.00 (Hurt INJUREREASON_ENERGY): health 320.00"));
    CHECK(has("3.000 injure #807 'bruised' (no health is left), losing 2.00 life a second"));
    CHECK(has("1.000 die #808 'slain' (Kill)"));
    CHECK(has("0.500 resistance of #811 'shielded' to INJUREREASON_FIRE set to 300.000"));
    // The brazier's 200 beside both, beyond Skin's resistance of 150, does nothing to either.
    CHECK(with_word(world.trace, "injure #812").empty());
    CHECK(with_word(world.trace, "injure #811").empty());
    // Each person screams by what harmed it: the one shot by the script screams shot, the slain
    // death, the others injured.
    std::vector<std::string> screams;
    for (const game::Presented& call : session.presented()) {
        if (call.call == "scream") screams.push_back(std::to_string(call.ms) + " " + std::get<std::string>(call.arguments.at(0)) + " " + game::label(world, *call.object));
    }
    CHECK(screams == std::vector<std::string>{"1000 shot #806 'shot'", "1000 death #808 'slain'", "1000 injured #809 'fallen'", "3000 injured #807 'bruised'"});
    const std::string capture = session.capture();
    CHECK(capture.find("'shielded' 'mod:Prototypes/bystander.e4p' at 460d6800 42700000 c4438000 role 1 resistance 1 43960000 commands") != std::string::npos);
    CHECK(capture.find("  fire 23 energy 00000000 temperature 00000000 fuel 3f800000 out\n") != std::string::npos);
    CHECK(global(capture, "gDead") == "gDead = true");
    CHECK(global(capture, "gInjured") == "gInjured = true");
    std::size_t lines = world.trace.size();
    issue_now(session, "Crush", "fallen", "fallen");
    CHECK(with_word(lines_from(world, lines), "injure #809 'fallen' (Injure INJUREREASON_ENERGY, 250.000): it is injured already").size() == 1);
    lines = world.trace.size();
    issue_now(session, "Overfill", "two", "two");
    CHECK(with_word(lines_from(world, lines), "energy of #802 'two' 0.000 to 5001.000 (SetEnergy)").size() == 1);
}

// A vehicle on a map without a collision world faces nowhere until it turns; turned to face y, its
// fire object 100 ahead of it in x stands 100 ahead of it in y.
TEST_CASE("A vehicle's fire objects turn with it") {
    const Root root("openem4-game-fire-turn");
    prepare_fire_objects(root);
    game::Session session({root.path}, fire_yard({{8, "van", "van", 500, 200}}), "yard");
    session.load_commands();
    issue_now(session, "FindTank", "van", "van");
    std::string capture = session.capture();
    CHECK(global(capture, "gX") == "gX = float 44160000");
    CHECK(global(capture, "gY") == "gY = float 43480000");
    session.issue("FaceNorth", "van", "van", 1000);
    session.issue("FindTank", "van", "van", 1050);
    session.run_until(1050);
    REQUIRE_FALSE(session.failed());
    capture = session.capture();
    CHECK(global(capture, "gX") == "gX = float 43fa0000");
    CHECK(global(capture, "gY") == "gY = float 43960000");
}

namespace {
// Written for these tests: the object lists, hiding, turning and placing, free positions,
// selectability, putting in base, picking up, dropping and unloading, and equipment from the map.
constexpr std::string_view unit_orders = R"(
int gAll;
int gCrates;
int gPrefixed;
int gDirect;
bool gHidden;
bool gFound;
float gX;
float gY;
float gZ;
bool gCarrying;
bool gCarryingObjects;
int gEquipment;
bool gDead;
object Lists : CommandScript
{
	Lists() { SetValidTargets(ACTOR_OBJECT | ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObjectList all = Game::GetGameObjects();
		gAll = all.GetNumObjects();
		GameObjectList c = Game::GetGameObjects("CRATE");
		gCrates = c.GetNumObjects();
		GameObjectList p = Game::GetGameObjectsWithPrefix("crate");
		gPrefixed = p.GetNumObjects();
		GameObjectList d("crate");
		gDirect = d.GetNumObjects();
	}
};
object Vanish : CommandScript { Vanish() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Target->Hide(); GameObject o(Target); gHidden = o.IsHidden(); } };
object Appear : CommandScript { Appear() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Target->Show(); GameObject o(Target); gHidden = o.IsHidden(); } };
object Blink : CommandScript { Blink() { SetValidTargets(ACTOR_OBJECT | ACTOR_VEHICLE | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.PushActionShowHide(ACTION_NEWLIST, false); o.PushActionWait(ACTION_APPEND, 1.f); o.PushActionShowHide(ACTION_APPEND, true); } };
object TurnNorth : CommandScript { TurnNorth() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetRotation(0.f, -1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f); } };
object TurnLike : CommandScript { TurnLike() { SetValidTargets(ACTOR_VEHICLE | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); Caller->SetRotation(&o); } };
object Drop500 : CommandScript { Drop500() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); Vector at = o.GetPosition(); o.SetPosition(Vector(at.x, at.y, 500.f)); o.UpdatePlacement(); gZ = o.GetPosition().z; } };
object Seek : CommandScript
{
	Seek() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector pos = Target->GetPosition();
		gFound = Game::FindFreePosition(Caller, pos, 100.f);
		gX = pos.x;
		gY = pos.y;
		gZ = pos.z;
	}
};
object SeekTight : CommandScript
{
	SeekTight() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector pos = Target->GetPosition();
		gFound = Game::FindFreePosition(Caller, pos, 10.f);
		gX = pos.x;
	}
};
object Lock : CommandScript { Lock() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT | ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::SetObjectsSelectable(false); } };
object Unlock : CommandScript { Unlock() { SetValidTargets(ACTOR_FLOOR | ACTOR_OBJECT | ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::SetObjectsSelectable(true); } };
object Garage : CommandScript { Garage() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.PushActionPutInBase(ACTION_NEWLIST); } };
object Grab : CommandScript { Grab() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionPickUp(ACTION_NEWLIST, Target); } };
object Release : CommandScript { Release() { SetValidTargets(ACTOR_PERSON | ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionDrop(ACTION_NEWLIST); } };
object Unload : CommandScript { Unload() { SetValidTargets(ACTOR_PERSON | ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionUnloadPerson(ACTION_NEWLIST); } };
object AskCarry : CommandScript { AskCarry() { SetValidTargets(ACTOR_PERSON | ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gCarrying = Caller->IsCarryingAnything(); gCarryingObjects = Caller->IsCarryingObjects(); } };
object AskKit : CommandScript { AskKit() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); gEquipment = p.GetEquipment(); gDead = p.IsDead(); if (p.GetEquipment() == EQUIP_PISTOL) gEquipment = 1; if (p.GetEquipment() == EQUIP_RIFLE) gEquipment = 2; } };
object Arm2 : CommandScript { Arm2() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.SetEquipment(EQUIP_PISTOL); } };
object Muddle : CommandScript
{
	Muddle() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject o(Target);
		o.SetRotation(0.f, -1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f);
		Target->Hide();
		Game::SetObjectsSelectable(false);
		Caller->PushActionFly(ACTION_APPEND);
	}
};
)";

constexpr std::string_view leave_log_mission = R"(
int gLeft;
object LeaveLog : MissionScript
{
	LeaveLog() {}
	void OnMissionLeft(GameObject *o) { gLeft = gLeft + 1; }
};
)";

// A content root with the fire tests' prototypes, a van of two transport seats and a boat of one,
// and the scripts above.
void prepare_units(const Root& root) {
    prepare_fire(root);
    root.write("Game/Command/units.script", unit_orders);
    root.write("Game/Mission/leavelog.script", leave_log_mission);
    put(root, "Prototypes/crate.e4p", fire_file("mod:Prototypes/crate.e4p", {}));
    put(root, "Prototypes/van.e4p", fire_file("mod:Prototypes/van.e4p", {}, {{"TaskType", 7}, {"NumPassengers", 1}, {"NumTransports", 2}}));
    put(root, "Prototypes/boat.e4p", fire_file("mod:Prototypes/boat.e4p", {}, {{"TaskType", 12}, {"NumPassengers", 1}, {"NumTransports", 1}}));
}

// The yard of the fire tests, every object holding every command of unit_orders.
content::E4mMap unit_yard(const std::vector<OnYard>& placed) {
    content::E4mMap map = fire_yard(placed);
    for (content::E4mObject& object : map.objects) {
        object.commands = {"Lists", "Vanish", "Appear", "Blink", "TurnNorth", "TurnLike", "Drop500", "Seek", "SeekTight", "Lock", "Unlock", "Garage",
                           "Grab", "Release", "Unload", "AskCarry", "AskKit", "Arm2", "Muddle"};
    }
    return map;
}
}

TEST_CASE("Scripts list the map's objects by name, by prefix and all, hide and show them, turn and place them, and a failed callback keeps it") {
    const Root root("openem4-game-unit-objects");
    prepare_units(root);
    game::Session session({root.path},
                          unit_yard({{2, "crate", "crate", 0}, {2, "Crate", "crate", 200}, {2, "crate_big", "crate", 400}, {8, "van", "van", 1000}, {16, "walker", "bystander", 2000}}),
                          "yard");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "Lists", "walker", "walker");
    std::string capture = session.capture();
    CHECK(global(capture, "gAll") == "gAll = int 5");
    CHECK(global(capture, "gCrates") == "gCrates = int 2");
    CHECK(global(capture, "gPrefixed") == "gPrefixed = int 3");
    CHECK(global(capture, "gDirect") == "gDirect = int 2");
    issue_now(session, "Vanish", "walker", "crate_big");
    capture = session.capture();
    CHECK(global(capture, "gHidden") == "gHidden = true");
    CHECK(capture.find("'crate_big' 'mod:Prototypes/crate.e4p' at 43c80000 00000000 c4438000 hidden commands") != std::string::npos);
    issue_now(session, "Appear", "walker", "crate_big");
    CHECK(global(session.capture(), "gHidden") == "gHidden = false");
    session.issue("Blink", "walker", "van", 1000);
    session.run_until(1500);
    CHECK(session.capture().find("'van' 'mod:Prototypes/van.e4p' at 447a0000 00000000 c4438000 selectable hidden") != std::string::npos);
    session.run_until(2500);
    CHECK(with_word(world.trace, "1.050 hide #804 'van' (action 1)").size() == 1);
    CHECK(with_word(world.trace, "2.150 show #804 'van' (action 3)").size() == 1);
    issue_now(session, "TurnNorth", "walker", "van");
    CHECK(session.capture().find("selectable facing 00000000 3f800000") != std::string::npos);
    issue_now(session, "Drop500", "walker", "#801");
    CHECK(with_word(world.trace, "place #801 'crate' at (0.00, 0.00, 500.00)").size() == 1);
    CHECK(with_word(world.trace, "place #801 'crate' at (0.00, 0.00, -782.00)").size() == 1);
    CHECK(global(session.capture(), "gZ") == "gZ = float c4438000");
    // The crate has turned in no way: it faces as the map placed it.
    const std::size_t lines = world.trace.size();
    issue_now(session, "TurnLike", "van", "#801");
    CHECK(with_word(lines_from(world, lines), "to face (1.000, 0.000) (SetRotation as #801 'crate')").size() == 1);
    issue_now(session, "Muddle", "walker", "van");
    CHECK(session.failed());
    CHECK(session.capture().find("'van' 'mod:Prototypes/van.e4p' at 447a0000 00000000 c4438000 selectable hidden facing 00000000 3f800000") != std::string::npos);
}

// On a yard without walkable ground, the first free point round a person standing on the point
// asked for lies one step, 40 units, south of it, the grid's first row; within 10 units there is
// none, and the point is left.
TEST_CASE("FindFreePosition writes the nearest free point and returns true, or leaves the point and returns false") {
    const Root root("openem4-game-unit-free");
    prepare_units(root);
    game::Session session({root.path}, unit_yard({{16, "seeker", "bystander", 1000}, {16, "stander", "bystander", 0}}), "yard");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "Seek", "seeker", "stander");
    std::string capture = session.capture();
    CHECK(global(capture, "gFound") == "gFound = true");
    CHECK(global(capture, "gX") == "gX = float 00000000");
    CHECK(global(capture, "gY") == "gY = float 42480000");
    CHECK(global(capture, "gZ") == "gZ = float c4438000");
    CHECK(with_word(world.trace, "free position for #801 'seeker' within 100.000 of (0.00, 0.00, -782.00): (0.00, 50.00, -782.00)").size() == 1);
    issue_now(session, "SeekTight", "seeker", "stander");
    capture = session.capture();
    CHECK(global(capture, "gFound") == "gFound = false");
    CHECK(global(capture, "gX") == "gX = float 00000000");
}

TEST_CASE("Nothing is selected while a mission has made nothing selectable, and a vehicle put in base leaves the map with its occupants") {
    const Root root("openem4-game-unit-base");
    prepare_units(root);
    content::E4mMap map = unit_yard({{8, "van", "van", 0}, {16, "crew", "firefighter", 0}, {16, "crew2", "firefighter", 500}});
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/leavelog.script");
    const game::World& world = session.world();
    game::seat(session.world(), session.find_object("crew"), session.find_object("van"), false, "the test");
    session.issue("Lock", "van", "van", 1000);
    session.select({"crew2"}, 1000);
    session.issue("Unlock", "van", "van", 2000);
    session.select({"crew2", "van"}, 2000);
    session.issue("Garage", "crew2", "van", 3000);
    session.run_until(3100);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "1.000 select #803 'crew2' refused: the mission has made nothing selectable").size() == 1);
    CHECK(with_word(world.trace, "2.000 select #803 'crew2' (the player)").size() == 1);
    CHECK(with_word(world.trace, "3.050 put #801 'van' in base: it leaves the map at the next tick boundary").size() == 1);
    CHECK(with_word(world.trace, "3.050 leave map #801 'van' at (0.00, 0.00, -782.00), occupants 1").size() == 1);
    const std::string capture = session.capture();
    CHECK(global(capture, "gLeft") == "gLeft = int 2");
    CHECK(capture.find("'van'") == std::string::npos);
    CHECK(capture.find("'crew'") == std::string::npos);
    CHECK(capture.find("selection 3\n") != std::string::npos);
}

TEST_CASE("A person picks up a person and drops it, a team unloads its patient, and a boat picks up a person into a transport seat") {
    const Root root("openem4-game-unit-carry");
    prepare_units(root);
    game::Session session({root.path},
                          unit_yard({{16, "team", "firefighter", 0}, {16, "patient", "bystander", 50}, {16, "other", "firefighter", 1000}, {16, "swimmer", "bystander", 1050},
                                     {8, "boat", "boat", 3000}, {16, "drowning", "bystander", 3060}, {16, "far", "bystander", 5000}}),
                          "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Grab", "team", "patient", 1000);
    session.issue("AskCarry", "team", "team", 1050);
    session.issue("Release", "team", "team", 2000);
    session.issue("Grab", "other", "swimmer", 2000);
    session.issue("Unload", "other", "other", 3000);
    session.issue("Unload", "other", "other", 4000);
    session.issue("Grab", "boat", "drowning", 4000);
    session.issue("Grab", "boat", "far", 4100);
    session.run_until(4200);
    REQUIRE_FALSE(session.failed());
    CHECK(global(session.capture(), "gCarrying") == "gCarrying = true");
    CHECK(global(session.capture(), "gCarryingObjects") == "gCarryingObjects = true");
    CHECK(with_word(world.trace, "1.050 carry #802 'patient' by #801 'team' (action 1)").size() == 1);
    CHECK(with_word(world.trace, "2.050 release #802 'patient' from #801 'team': drop, action 2").size() == 1);
    CHECK(with_word(world.trace, "3.050 release #804 'swimmer' from #803 'other': unload, action 4").size() == 1);
    CHECK(with_word(world.trace, "4.050 unload #803 'other': it carries no one").size() == 1);
    CHECK(with_word(world.trace, "4.050 enter #806 'drowning' into #805 'boat' (action 6, picked up): transport 1 of 1").size() == 1);
    CHECK(with_word(world.trace, "4.150 pick up #807 'far' by #805 'boat' refused: #805 'boat' has no free transport seat (1 of 1 taken)").size() == 1);
}

TEST_CASE("The map's persons hold a pistol or a rifle by their equipment bits and are dead by their injured byte's second bit") {
    const Root root("openem4-game-unit-kit");
    prepare_units(root);
    content::E4mMap map = unit_yard({{16, "marauder", "bystander", 0}, {16, "sniper", "bystander", 500}, {16, "engineer", "bystander", 1000}, {16, "victim", "bystander", 1500}});
    map.objects[0].equipment = 0x40;
    map.objects[1].equipment = 0x80;
    map.objects[2].equipment = 0x2000;
    map.objects[3].injured = true;
    map.objects[3].dead = true;
    map.objects[3].life = 0;
    map.objects[3].health = 0;
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::World& world = session.world();
    const auto kit = [&](std::string_view person) {
        issue_now(session, "AskKit", person, person);
        return global(session.capture(), "gEquipment");
    };
    CHECK(kit("marauder") == "gEquipment = int 1");
    CHECK(kit("sniper") == "gEquipment = int 2");
    CHECK(kit("engineer") == "gEquipment = int 0");
    issue_now(session, "AskKit", "victim", "victim");
    CHECK(global(session.capture(), "gDead") == "gDead = true");
    session.run_until(5000);
    CHECK(with_word(world.trace, "die #804").empty());
    issue_now(session, "Arm2", "engineer", "engineer");
    CHECK(kit("engineer") == "gEquipment = int 1");
    const std::string capture = session.capture();
    CHECK(capture.find("'marauder' 'mod:Prototypes/bystander.e4p' at 00000000 00000000 c4438000 role 1 tool 9 commands") != std::string::npos);
    CHECK(capture.find("'sniper' 'mod:Prototypes/bystander.e4p' at 43fa0000 00000000 c4438000 role 1 tool 10 commands") != std::string::npos);
}

namespace {
constexpr std::string_view trigger_mission = R"(
int gEntered;
int gSquadInside;
object Gatekeeper : MissionScript
{
	Gatekeeper() {}
	void OnTrigger(const char *Trigger, Actor *Collider) { gEntered = gEntered + 1; }
};
)";

constexpr std::string_view trigger_orders = R"(
bool gSquad;
object CloseAll : CommandScript { CloseAll() { SetValidTargets(ACTOR_FLOOR | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::DeactivateTrigger("ALL"); } };
object OpenAll : CommandScript { OpenAll() { SetValidTargets(ACTOR_FLOOR | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::ActivateTrigger("all"); } };
object CloseBadly : CommandScript { CloseBadly() { SetValidTargets(ACTOR_FLOOR | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Game::DeactivateTrigger("people"); Caller->PushActionFly(ACTION_APPEND); } };
object AskSquad : CommandScript { AskSquad() { SetValidTargets(ACTOR_FLOOR | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gSquad = Game::IsSquadInTrigger("cars"); } };
)";

content::E4mTrigger kinded(std::string name, std::uint32_t kinds, std::string target = {}, float z = -782, float height = 0) {
    content::E4mTrigger made = square(std::move(name), 400, -100, 600, 100);
    for (auto& point : made.points) point[2] = z;
    made.kinds = kinds;
    made.target = std::move(target);
    made.height = height;
    return made;
}
}

// Two persons, a civilian and a firefighter, and two vehicles, a squad van and a civil car, cross
// the same square on a yard without walkable ground; each trigger reports those its kinds select.
TEST_CASE("Triggers report the movers their kinds select, between their heights, and none while switched off") {
    const Root root("openem4-game-trigger-kinds");
    prepare_units(root);
    root.write("Game/Mission/gatekeeper.script", trigger_mission);
    root.write("Game/Command/triggers.script", trigger_orders);
    put(root, "Prototypes/car.e4p", fire_file("mod:Prototypes/car.e4p", {}, {{"TaskType", 0}}));
    content::E4mMap map = unit_yard({{16, "walker", "bystander", 0, 0}, {16, "crew", "firefighter", 0, 20}, {8, "van", "van", -2000, -20}, {8, "car", "car", -2000, 40}});
    map.triggers = {kinded("cars", 2), kinded("people", 4), kinded("squads", 16 | 32), kinded("named", 4 | 8, "WALKER"), kinded("objects", 1),
                    kinded("high", 0, {}, -482), kinded("tall", 0, {}, -1082, 200), kinded("all", 0)};
    game::Session session({root.path}, map, "kinds");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/gatekeeper.script");
    const game::World& world = session.world();
    session.issue("CloseAll", "walker", 0, 0, 1000);
    session.issue("AskSquad", "walker", 0, 0, 7700);
    session.move("walker", 1000, 0, 1000);
    session.move("crew", 1000, 20, 1000);
    session.move("van", 1000, -20, 1000);
    session.move("car", 1000, 40, 1000);
    session.run_until(12000);
    REQUIRE_FALSE(session.failed());
    std::vector<std::string> entered;
    for (const std::string& line : world.trace) {
        if (line.find("' entered") != std::string::npos || line.find("entered while") != std::string::npos) entered.push_back(line);
    }
    // Neither the trigger drawn 300 units up nor the one whose top lies 100 below the yard reports
    // anyone, nor the one for objects; the one for all is switched off at 1 s.
    CHECK(entered == std::vector<std::string>{
              "5.100 trigger 'people': #801 'walker' entered",
              "5.100 trigger 'people': #802 'crew' entered",
              "5.100 trigger 'squads': #802 'crew' entered",
              "5.100 trigger 'named': #801 'walker' entered",
              "5.100 trigger 'all': #801 'walker' entered while it is switched off",
              "5.100 trigger 'all': #802 'crew' entered while it is switched off",
              "7.600 trigger 'cars': #803 'van' entered",
              "7.600 trigger 'cars': #804 'car' entered",
              "7.600 trigger 'squads': #803 'van' entered",
              "7.600 trigger 'all': #803 'van' entered while it is switched off",
              "7.600 trigger 'all': #804 'car' entered while it is switched off",
          });
    std::string capture = session.capture();
    CHECK(global(capture, "gSquad") == "gSquad = true");
    // A call for each tick inside: a person crosses the square in 40 ticks and a vehicle in 10.
    // 'people' reports both persons, 'named' the walker, 'squads' the crew and the van, 'cars'
    // both vehicles; 'all' is switched off.
    CHECK(global(capture, "gEntered") == "gEntered = int 190");
    CHECK(capture.find("trigger 7 'all' off inside") != std::string::npos);
    // A callback that fails leaves the trigger it switched off so.
    issue_now(session, "CloseBadly", "walker", 0, 0);
    CHECK(session.capture().find("trigger 1 'people' off inside") != std::string::npos);
    // Switched on again, the trigger for all reports the walker coming back: 40 ticks in each of
    // 'named' and 'all'.
    session.issue("OpenAll", "walker", 0, 0, 12000);
    session.move("walker", 0, 0, 12000);
    session.run_until(20000);
    CHECK(with_word(world.trace, "16.150 trigger 'all': #801 'walker' entered").size() == 1);
    CHECK(global(session.capture(), "gEntered") == "gEntered = int 270");
    // Switched off while the walker walks back in and on again while it stands inside, the
    // trigger reports it from the next tick, as the original did a vehicle.
    session.issue("CloseAll", "walker", 0, 0, 20000);
    session.move("walker", 500, 0, 20000);
    session.issue("OpenAll", "walker", 0, 0, 24000);
    session.run_until(24100);
    CHECK(with_word(world.trace, "22.050 trigger 'all': #801 'walker' entered while it is switched off").size() == 1);
    CHECK(with_word(world.trace, "enter Gatekeeper::OnTrigger('all', #801 'walker')").back().starts_with("24.050 "));
}

namespace {
// A pumper's cannon as Data's Extinguish and Cool use it.
constexpr std::string_view cannon_orders = R"(
bool gReach;
object CannonSpray : CommandScript
{
	CannonSpray() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Caller);
		GameObject o(Target);
		gReach = v.CheckExtinguishDistance(o);
		if (!gReach)
		{
			Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_EXTINGUISH);
			Caller->PushActionExtinguish(ACTION_APPEND, Target, 25.f);
		}
		else
			Caller->PushActionExtinguish(ACTION_NEWLIST, Target, 25.f);
	}
};
object CannonCool : CommandScript { CannonCool() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionCool(ACTION_NEWLIST, Target); } };
)";
}

// A pumper 3,000 units from the brazier is out of its cannon's reach of the straw, drives to the
// spraying point and puts the straw out; another, beside the dry wood, cools it so that it never
// catches (chosen reach and water, probe 35).
TEST_CASE("A vehicle's cannon puts out a fire from within its reach, driving there first, and cools what it would light") {
    const Root root("openem4-game-cannon");
    prepare_units(root);
    root.write("Game/Command/cannon.script", cannon_orders);
    put(root, "Prototypes/pumper.e4p", fire_file("mod:Prototypes/pumper.e4p", {}, {{"TaskType", 8}}));
    content::E4mMap map = fire_yard({{2, "brazier", "brazier", 0}, {2, "straw", "straw", 150}, {2, "dry", "dry", -150}, {8, "pumper", "pumper", 3000}, {8, "cooler", "pumper", -400}});
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Kindle", "brazier", "brazier", 1000);
    session.issue("CannonCool", "cooler", "dry", 1000);
    session.issue("CannonSpray", "pumper", "straw", 5000);
    session.run_until(60000);
    REQUIRE_FALSE(session.failed());
    CHECK(global(session.capture(), "gReach") == "gReach = false");
    const std::vector<std::string> lines = fire_lines(world);
    CHECK(std::ranges::find(lines, "8.850 ignite #802 'straw' fire 7 (Straw): heat") != lines.end());
    CHECK(std::ranges::count_if(lines, [](const std::string& line) { return line.find("extinguish #802 'straw' fire 7 (Straw) by water") != std::string::npos; }) >= 1);
    CHECK(std::ranges::none_of(lines, [](const std::string& line) { return line.find("'dry'") != std::string::npos; }));
    CHECK(with_word(world.trace, "start #805 'cooler' action 1 cool #803 'dry'").size() == 1);
}

namespace {
// A vehicle prototype with hose connectors as children named connector0 and so on, as the GTF holds
// them, and integer attributes on its root.
std::string connector_file(std::string_view logical, const std::vector<std::array<float, 3>>& connectors, const std::vector<std::pair<std::string, std::int32_t>>& attributes) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    const auto open = [&](std::string_view name, std::uint32_t children) {
        u32(1);
        text(name);
        u32(children);
    };
    text(logical);
    u32(1);
    open("Prototype", 1);
    open("Children", static_cast<std::uint32_t>(connectors.size()));
    for (std::size_t i = 0; i < connectors.size(); ++i) {
        open("Child", 0);
        u32(4);
        text("Name");
        u32(4);
        text("connector" + std::to_string(i));
        for (std::size_t axis = 0; axis < 3; ++axis) {
            text(axis == 0 ? "PosX" : axis == 1 ? "PosY" : "PosZ");
            u32(2);
            u32(std::bit_cast<std::uint32_t>(connectors[i][axis]));
        }
    }
    u32(0);
    u32(static_cast<std::uint32_t>(attributes.size()));
    for (const auto& [name, value] : attributes) {
        text(name);
        u32(1);
        u32(static_cast<std::uint32_t>(value));
    }
    return out;
}

// Joining hoses to a vehicle's connectors as Data's AttachFireHose does, and taking one off as
// its RemoveFirehose does.
constexpr std::string_view connector_orders = R"(
bool gFree;
bool gUsing;
object Couple : CommandScript
{
	Couple() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_FREE_CONNECTOR);
		Caller->PushActionCheckFreeConnector(ACTION_APPEND, Target);
		Caller->PushActionUseEquipment(ACTION_APPEND, Target, childID, 1.0f);
	}
};
object Uncouple : CommandScript
{
	Uncouple() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject h = Caller->GetHydrant();
		Vehicle v(&h);
		Vector at;
		if (!v.GetUsedConnectorPosition(Caller, at))
			return;
		Caller->PushActionMoveWithHose(ACTION_NEWLIST, at);
		Caller->PushActionUseEquipment(ACTION_APPEND, &h, childID, 10.0f);
	}
};
object AskConnector : CommandScript { AskConnector() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); gFree = v.IsConnectorFree(); gUsing = v.IsUsingConnector(Caller); } };
)";
}

// A tanker of two connectors, one each side 100 behind its origin: two hosemen join it, a third
// finds none free and its use never starts; one comes off, after which a connector is free; the
// tanker's deletion takes the other off (chosen points and reach, probe 35).
TEST_CASE("Hoses join a vehicle's free connectors, one finds none free, and a deleted vehicle takes them off") {
    const Root root("openem4-game-connectors");
    prepare_units(root);
    root.write("Game/Command/connectors.script", connector_orders);
    put(root, "Prototypes/tanker2.e4p", connector_file("mod:Prototypes/tanker2.e4p", {{-100, 45, 30}, {-100, -45, 30}}, {{"TaskType", 200}}));
    game::Session session({root.path},
                          fire_yard({{8, "gtf", "tanker2", 0}, {16, "one", "firefighter", -300, 300}, {16, "two", "firefighter", -300, -300}, {16, "three", "firefighter", 300, 0}}), "yard");
    session.load_commands();
    const game::World& world = session.world();
    for (const char* hoseman : {"one", "two", "three"}) session.issue("ArmHose", hoseman, 0, 0, 500);
    session.issue("Couple", "one", "gtf", 1000);
    session.issue("Couple", "two", "gtf", 1000);
    session.issue("Couple", "three", "gtf", 8000);
    session.issue("AskConnector", "one", "gtf", 15000);
    session.run_until(15000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "hose 1 joins #802 'one' to #801 'gtf' connector 0").size() == 1);
    CHECK(with_word(world.trace, "hose 2 joins #803 'two' to #801 'gtf' connector 1").size() == 1);
    CHECK(with_word(world.trace, "check #801 'gtf' by #804 'three': no free connector, so its next actions go").size() == 1);
    std::string capture = session.capture();
    CHECK(global(capture, "gFree") == "gFree = false");
    CHECK(global(capture, "gUsing") == "gUsing = true");
    CHECK(capture.find("  connectors 2 3\n") != std::string::npos);
    session.issue("Uncouple", "one", "one", 16000);
    session.issue("AskConnector", "three", "gtf", 40000);
    session.run_until(40000);
    CHECK(with_word(world.trace, "hose 1 off #802 'one': taken off by action").size() == 1);
    capture = session.capture();
    CHECK(global(capture, "gFree") == "gFree = true");
    CHECK(global(capture, "gUsing") == "gUsing = false");
    CHECK(capture.find("  connectors free 3\n") != std::string::npos);
    game::remove_object(session.world(), session.find_object("gtf"));
    CHECK(world.trace.back() == "40.000 hose 2 off #803 'two': #801 'gtf' was deleted");
    CHECK(session.capture().find(" hose ") == std::string::npos);
}

// Needs a lawful installation, as above. Mission 01's heap set alight, and a called RW's
// firefighter putting it out through Data's commands, with the extinguisher and with a hose joined
// to a hydrant.
TEST_CASE("Installed commands put out mission 01's heap with an extinguisher and with a hose joined to a hydrant") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/m01.e4m")));
    const auto play = [&](bool hose) {
        auto session = std::make_unique<game::Session>(roots, map, "mod:Maps/m01.e4m");
        session->load_commands();
        session->burn("Heap", 1000);
        session->call("RW", -1350, 1250, 1000);
        session->issue("EmptyCar", "RW", "RW", 40000);
        session->issue(hose ? "GetFirehose" : "GetExtinguisher", "FIREFIGHTER", "RW", 42000);
        if (hose) session->issue("AttachFireHose", "FIREFIGHTER", "#3475", 52000);
        session->issue("Extinguish", "FIREFIGHTER", "Heap", hose ? 75000 : 50000);
        session->run_until(100000);
        return session;
    };
    const auto extinguisher = play(false);
    const std::vector<std::string>& e = extinguisher->world().trace;
    CHECK(with_word(e, "46.300 equip #96309 'FIREFIGHTER' with fire extinguisher (from #96308 'RW', action 114)").size() == 1);
    CHECK(with_word(e, "75.300 extinguish #70274 'Heap' fire 1807 (heapm01) by water, with 77.89% left to burn").size() == 1);
    const auto with_hose = play(true);
    const std::vector<std::string>& h = with_hose->world().trace;
    CHECK(with_word(h, "61.600 hose 1 joins #96309 'FIREFIGHTER' to #3475 'hydrant01' (action 118)").size() == 1);
    CHECK(with_word(h, "62.700 ignite #562 'Unnamed' fire 1293 (TreeSmall): heat").size() == 1);
    CHECK(with_word(h, "98.850 extinguish #70274 'Heap' fire 1807 (heapm01) by water, with 62.31% left to burn").size() == 1);
}

namespace {
// Written for these tests: a mission that ends once a command starts its timer "succeed" or
// "fail", keeps what its action callbacks hear and answers an aborted action with ACTION_SKIP; one
// whose Start fails; and commands reaching what mission 01 asks of the world.
constexpr std::string_view salvage_mission = R"(
int gUpdates;
int gHeard;
int gOwner;
int gFirst;
int gSecond;
int gThird;
float gX;
object Salvage : MissionScript
{
	Salvage() { gUpdates = 0; gHeard = 0; }
	void Update() { gUpdates = gUpdates + 1; }
	MissionState GetMissionState()
	{
		if (Mission::TimerIsStarted("succeed")) return MISSION_SUCCEEDED;
		if (Mission::TimerIsStarted("fail")) return MISSION_FAILED;
		return MISSION_RUNNING;
	}
	ActionCallbackResult OnPreAction(const char *Action, ActionCallback *Data)
	{
		gHeard = gHeard + 1;
		gOwner = Data->Owner->GetID();
		gFirst = Data->Parameters[0].iValue;
		gSecond = Data->Parameters[1].iValue;
		gThird = Data->Parameters[2].iValue;
		gX = Data->Parameters[0].fValue;
		return ACTION_CONTINUE;
	}
	ActionCallbackResult OnPostAction(const char *Action, ActionCallback *Data)
	{
		gHeard = gHeard + 1;
		gOwner = Data->Owner->GetID();
		gFirst = Data->Parameters[0].iValue;
		gSecond = Data->Parameters[1].iValue;
		gThird = Data->Parameters[2].iValue;
		gX = Data->Parameters[0].fValue;
		return ACTION_CONTINUE;
	}
	ActionCallbackResult OnAbortAction(const char *Action, ActionCallback *Data) { gHeard = gHeard + 1; return ACTION_SKIP; }
	const char *GetFailReason() { return "TOO_LATE"; }
	const char *GetFailComment() { return "RESCUE_FAIL"; }
	const char *GetSuccessComment(Mission::MissionScoring *scoring) { return "RESCUE_DONE"; }
};
)";

constexpr std::string_view stalled_mission = R"(
object Stalled : MissionScript
{
	void Start() { ActorList none = Game::GetActors("Nobody"); none.GetActor(0); }
	void Update() {}
	MissionState GetMissionState() { return MISSION_SUCCEEDED; }
};
)";

constexpr std::string_view salvage_orders = R"(
bool gBlocked;
bool gPulling;
bool gHas;
bool gDone;
bool gAll;
bool gRunning;
bool gStarted;
bool gOther;
bool gPositive;
bool gNegative;
bool gValid;
bool gNamed;
bool gIdle;
bool gFree;
int gActions;
int gCount;
int gTicks;
float gRain;
int gCounts[12];
object Drag : CommandScript { Drag() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, Target, TARGET_OBJECTSURFACE); Caller->PushActionPull(ACTION_APPEND, Target); } };
object Grip : CommandScript { Grip() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionPull(ACTION_NEWLIST, Target); } };
object LetGo : CommandScript { LetGo() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionStopPulling(ACTION_NEWLIST); } };
object AskFree : CommandScript { AskFree() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); gBlocked = o.IsFlagSet(OF_BLOCKED); gPulling = Caller->IsPulling(); } };
object Stroll : CommandScript { Stroll() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, Vector(-150, 300, -782), false); } };
object Stay : CommandScript { Stay() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_NEWLIST, 1.f); } };
object Succeed : CommandScript { Succeed() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Mission::StartSingleTimer("succeed", 100.f); } };
object Fail : CommandScript { Fail() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Mission::StartSingleTimer("fail", 100.f); } };
object Plan : CommandScript
{
	Plan() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		gAll = Mission::AllObjectivesAccomplished();
		Mission::AddObjective("SAVE", "OBJ_SAVE", "OBJ_SAVED");
		Mission::AddObjective("GUARD");
		gHas = Mission::HasObjective("SAVE") && !Mission::HasObjective("save");
		gDone = Mission::IsObjectiveAccomplished("SAVE") || Mission::IsObjectiveAccomplished("NONE");
		Mission::SetObjectiveAccomplished("SAVE", true);
		gAll = gAll && !Mission::AllObjectivesAccomplished();
		Mission::StartCutScene();
		gRunning = Mission::IsCutSceneRunning();
		gRain = Weather::GetRainIntensity();
		Weather::SetRainIntensity(0.5f);
		Weather::SetRainVisible(false);
		Game::EnableUpdateMissionOnPause(true);
		Mission::StartSingleTimer("Wait", 5.f);
		gStarted = Mission::TimerIsStarted("Wait");
		gOther = Mission::TimerIsStarted("wait");
		gPositive = Mission::IsDefaultLogicPositive();
		gNegative = Mission::IsDefaultLogicNegative();
	}
};
object Finish : CommandScript { Finish() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Mission::SetObjectiveAccomplished("GUARD", true); gAll = Mission::AllObjectivesAccomplished(); Mission::EndCutScene(); gRunning = Mission::IsCutSceneRunning(); } };
object PlanTwice : CommandScript { PlanTwice() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Mission::AddObjective("SAVE", "OBJ_SAVE", "OBJ_SAVED"); } };
object PlanBadly : CommandScript { PlanBadly() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Mission::StartCutScene(); Weather::SetRainIntensity(1.f); Mission::AddObjective("LATE"); Caller->PushActionFly(ACTION_APPEND); } };
object Count : CommandScript
{
	Count() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		gCounts[0] = Mission::GetCounter("Persons");
		gCounts[1] = Mission::GetCounter("civils");
		gCounts[2] = Mission::GetCounter("Squads");
		gCounts[3] = Mission::GetCounter("Animals");
		gCounts[4] = Mission::GetCounter("Injured Persons");
		gCounts[5] = Mission::GetCounter("Dead Animals");
		gCounts[6] = Mission::GetCounter("Civil deaths");
		gCounts[7] = Mission::GetCounter("Civil injuries");
		gCounts[8] = Mission::GetCounter("Person deaths");
		gCounts[9] = Mission::GetCounter("Contaminated Persons");
		gCounts[10] = Mission::GetCounter("Squad Vehicles");
		gCounts[11] = Mission::GetCounter("Objects");
	}
};
object Slay : CommandScript { Slay() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Kill(); } };
object SlayBadly : CommandScript { SlayBadly() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Kill(); ActorList none = Game::GetActors("Nobody"); none.GetActor(0); } };
object Wound : CommandScript { Wound() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.Injure(INJUREREASON_UNKNOWN); } };
object Flee : CommandScript
{
	Flee() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		PathList paths("ESCAPE");
		gCount = paths.GetNumPaths();
		Path kept = *paths.GetPath(0);
		kept.SetOnFinishDeleteObject(false);
		Person p(Caller);
		p.SetEscapePath("escape");
		p.SetFleeing(true);
	}
};
object Leave : CommandScript { Leave() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetEscapePath("Exit"); p.SetFleeing(true); } };
object Panic : CommandScript { Panic() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetFleeing(true); } };
object Calm : CommandScript { Calm() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetFleeing(false); } };
object Lost : CommandScript { Lost() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetEscapePath("Nowhere"); } };
object Mark : CommandScript { Mark() { SetValidTargets(ACTOR_OBJECT | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetHighlighted(true); o.SetHighlighted(true); } };
object Unmark : CommandScript { Unmark() { SetValidTargets(ACTOR_OBJECT | ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetHighlighted(false); } };
object Find : CommandScript
{
	Find() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Actor a = Game::GetActor(801);
		Actor none = Game::GetActor(9999);
		gValid = a.IsValid() && !none.IsValid();
		gNamed = a.HasName("PLANK") && !a.HasName("plan");
		GameObject v(Game::GetActor(804));
		gIdle = v.IsIdle();
		gActions = v.GetNumActions();
		PersonList trapped("TRAPPED");
		gCounts[0] = trapped.GetNumPersons();
		gCounts[1] = Game::GetFirefighters().GetNumPersons();
		gCounts[2] = Game::GetDoctors().GetNumPersons();
		gCounts[3] = Game::GetParamedics().GetNumPersons();
		VehicleList vans(VT_FIREFIGHTERS_RW, VT_FIREFIGHTERS_RW);
		gCounts[4] = vans.GetNumVehicles();
		gCounts[5] = vans.GetVehicle(0)->GetID();
		VehicleList boats(VT_FIREFIGHTERS_FMB, VT_FIREFIGHTERS_TFMB);
		gCounts[6] = boats.GetNumVehicles();
		gFree = Game::ExistsFreeVehicle(VT_FIREFIGHTERS_RW, 0, 0);
	}
};
object FindBadly : CommandScript { FindBadly() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gFree = Game::ExistsFreeVehicle(VT_FIREFIGHTERS_RW, 1, 0); } };
object Show : CommandScript
{
	Show() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Game::CreateAreaLightsAroundTrigger("yard", "arealight", 400.f);
		Game::ShowHelpTextWindow("HELP");
		Game::ShowHelpTextWindow("HELP", 0);
		Game::CloseHelpTextWindow();
		Audio::PlaySoundtrack("1");
		Audio::SetMusicLevel(0.5f);
		ScriptInterface::BlinkActionButton("EmptyCar");
		ScriptInterface::BlinkCrewButton("RW", true);
		gRunning = ScriptInterface::IsCurrentCommand("Pull") || ScriptInterface::IsEquipmentMenuOpen() || ScriptInterface::IsFireDepartmentVehicleSelected("RW");
		gCount = ScriptInterface::GetNumVehicleCrewMembersAdded();
		gTicks = System::GetTickCount();
		System::Log("?logged");
	}
};
)";

constexpr const char* salvage_commands[]{"Drag", "Grip", "LetGo", "AskFree", "Stroll", "Stay", "Succeed", "Fail", "Plan", "Finish", "PlanTwice", "PlanBadly", "Count",
                                         "Slay", "SlayBadly", "Wound", "Flee", "Leave", "Panic", "Calm", "Lost", "Mark", "Unmark", "Find", "FindBadly", "Show"};

// A content root with the fire tests' prototypes, a medic's, personnel unit files naming the
// firefighter and the medic, and the scripts above.
void prepare_salvage(const Root& root) {
    prepare_units(root);
    root.write("Game/Command/salvage.script", salvage_orders);
    root.write("Game/Mission/salvage.script", salvage_mission);
    root.write("Game/Mission/stalled.script", stalled_mission);
    put(root, "Prototypes/medic.e4p", fire_file("mod:Prototypes/medic.e4p", {}, {{"Role", 2}}, "Skin"));
    put(root, "Units/Personnel/Test/FIREFIGHTER/unit.xml", unit_xml("FIREFIGHTER", "mod:Prototypes/firefighter.e4p", "3", "22", "<price value=\"25\" />"));
    put(root, "Units/Personnel/Test/DOCTOR/unit.xml", unit_xml("DOCTOR", "mod:Prototypes/medic.e4p", "3", "22", "<price value=\"25\" />"));
}

// The fire tests' flat yard: a plank lying on a trapped, injured civilian, a firefighter 150 units
// west, a van of type VT_FIREFIGHTERS_RW, two civilians at the starts of the paths Escape and
// Exit, which delete what reaches their ends, a medic and a dead animal. IDs from 801.
content::E4mMap salvage_yard() {
    content::E4mMap map = fire_yard({{2, "plank", "crate", 0},
                                     {16, "trapped", "bystander", 40},
                                     {16, "puller", "firefighter", -150},
                                     {8, "van", "van", 1000},
                                     {16, "runner", "bystander", 0, 1000},
                                     {16, "leaver", "bystander", 0, 1500},
                                     {16, "medic", "medic", 500, -500},
                                     {16, "dog", "bystander", -500, -500}});
    for (content::E4mObject& object : map.objects) object.commands.assign(std::begin(salvage_commands), std::end(salvage_commands));
    map.objects[0].blocks = "Trapped";
    map.objects[0].flags = 0xa0;
    map.objects[1].flags = game::blocked_flag;
    map.objects[1].role = 1;
    map.objects[1].injured = true;
    map.objects[1].life = 500;
    map.objects[1].life_drain = 1;
    map.objects[7].role = 5;
    map.objects[7].injured = true;
    map.objects[7].dead = true;
    map.objects[7].life = 0;
    const auto path = [](std::string name, float y) {
        content::E4mPath made{};
        made.name = std::move(name);
        made.mode = content::PathMode::forward;
        made.points = {{0, y, -782}, {400, y, -782}};
        made.lane_offsets = {0};
        made.speed = 2;
        made.delete_at_end = true;
        return made;
    };
    map.paths = {path("Escape", 1000), path("Exit", 1500)};
    return map;
}

// A global of the commands or the mission above: other loaded scripts hold globals of the same
// names, which global would find first.
std::string orders_global(const std::string& capture, std::string_view name) { return global(capture.substr(capture.find("'mod:Scripts/Game/Command/salvage.script' root")), name); }
std::string mission_global(const std::string& capture, std::string_view name) { return global(capture.substr(capture.find("'mod:Scripts/Game/Mission/salvage.script' root")), name); }

std::string bits_of(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", std::bit_cast<std::uint32_t>(value));
    return text;
}
}

// The parameters of a move are the bits of its target's coordinates (inventory section 8, probe
// 12); the mission hears of a removal inside the call that removes, and of a start or end at the
// delivery after it (session.cpp).
TEST_CASE("The mission hears of actions starting, ending and, once started, removed, by the engine's names, with their parameters") {
    const Root root("openem4-game-action-callbacks");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/salvage.script");
    session.world().enter_reach = 100;
    const game::World& world = session.world();
    session.issue("Stroll", "puller", 0, 0, 1000);
    session.run_until(1050);
    REQUIRE(with_word(world.trace, "Salvage::OnPreAction") == std::vector<std::string>{"1.050 enter Salvage::OnPreAction('EActionFindPath', #803 'puller' action 1) [load 4]",
                                                                                     "1.050 return Salvage::OnPreAction = 0"});
    std::string capture = session.capture();
    CHECK(mission_global(capture, "gOwner") == "gOwner = int 803");
    CHECK(mission_global(capture, "gFirst") == "gFirst = int " + std::to_string(std::bit_cast<std::int32_t>(-150.f)));
    CHECK(mission_global(capture, "gSecond") == "gSecond = int " + std::to_string(std::bit_cast<std::int32_t>(300.f)));
    CHECK(mission_global(capture, "gX") == "gX = float " + bits_of(-150.f));
    session.issue("Stay", "puller", 0, 0, 2000);
    session.issue("Grip", "puller", "plank", 2500);
    session.run_until(2600);
    // The wait replaced the running move and the pull the running wait, each removed: OnAbortAction
    // answers ACTION_SKIP, which changes nothing.
    CHECK(with_word(world.trace, "Salvage::OnAbortAction") == std::vector<std::string>{"2.000 enter Salvage::OnAbortAction('EActionFindPath', #803 'puller' action 1) [load 4]",
                                                                                     "2.000 return Salvage::OnAbortAction = 1",
                                                                                     "2.500 enter Salvage::OnAbortAction('EActionWait', #803 'puller' action 2) [load 4]",
                                                                                     "2.500 return Salvage::OnAbortAction = 1"});
    CHECK(with_word(world.trace, "'EActionWait'").size() == 2);
    // The pull is refused from 150 units away and still heard of, as ended, naming the plank.
    CHECK(with_word(world.trace, "pull #801 'plank' by #803 'puller' refused").size() == 1);
    CHECK(with_word(world.trace, "2.550 enter Salvage::OnPostAction('EActionPull', #803 'puller' action 3)").size() == 1);
    capture = session.capture();
    CHECK(mission_global(capture, "gFirst") == "gFirst = int 801");
    CHECK(mission_global(capture, "gHeard") == "gHeard = int 6");
    CHECK_FALSE(session.failed());
}

TEST_CASE("A person pulls a plank off the person it lies on, who loses OF_BLOCKED, drags it along and lets go of it") {
    const Root root("openem4-game-pull");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    // The map's BlockedTarget names the trapped person, without case.
    CHECK(session.capture().find("'plank' 'mod:Prototypes/crate.e4p' at 00000000 00000000 c4438000 flags 000000a0 lies on 2 commands") != std::string::npos);
    issue_now(session, "AskFree", "puller", "trapped");
    std::string capture = session.capture();
    CHECK(orders_global(capture, "gBlocked") == "gBlocked = true");
    CHECK(orders_global(capture, "gPulling") == "gPulling = false");
    session.issue("Drag", "puller", "plank", 1000);
    session.run_until(5000);
    REQUIRE_FALSE(session.failed());
    const std::vector<std::string> pulled = with_word(world.trace, "plank' by #803");
    REQUIRE(pulled.size() == 1);
    CHECK(pulled[0].ends_with(" pull #801 'plank' by #803 'puller' (action 2)"));
    CHECK(with_word(world.trace, "free #802 'trapped' from under #801 'plank' (action 2)").size() == 1);
    issue_now(session, "AskFree", "puller", "trapped");
    capture = session.capture();
    CHECK(orders_global(capture, "gBlocked") == "gBlocked = false");
    CHECK(orders_global(capture, "gPulling") == "gPulling = true");
    CHECK(capture.find(" lies on ") == std::string::npos);
    CHECK(capture.find(" pulls 1 ") != std::string::npos);
    // A second pull of anything is refused while it pulls.
    issue_now(session, "Grip", "puller", "plank");
    session.run_until(5050);
    CHECK(with_word(world.trace, "refused: #801 'plank' is pulled by #803 'puller'").size() == 1);
    session.issue("Stroll", "puller", 0, 0, 6000);
    session.run_until(12000);
    CHECK(position(session, "puller") == game::Vec3{-150, 300, -782});
    // It trails 105 units behind.
    const game::Vec3 left = position(session, "plank");
    CHECK(std::abs(std::hypot(left[0] + 150, left[1] - 300) - 105) < 0.01f);
    issue_now(session, "LetGo", "puller", 0, 0);
    session.run_until(12050);
    CHECK(with_word(world.trace, "let go of #801 'plank' by #803 'puller'").size() == 1);
    session.issue("Stroll", "medic", 0, 0, 13000);
    session.run_until(20000);
    CHECK(position(session, "plank") == left);
    issue_now(session, "LetGo", "puller", 0, 0);
    session.run_until(20050);
    CHECK(world.trace.back().ends_with(" stop pulling #803 'puller': it pulls nothing"));
}

TEST_CASE("Update and GetMissionState run at the end of every tick, and MISSION_FAILED or MISSION_SUCCEEDED ends the mission, after which no tick runs") {
    const Root root("openem4-game-mission-end");
    prepare_salvage(root);

    SECTION("a failure calls GetFailReason and GetFailComment") {
        game::Session session({root.path}, salvage_yard(), "yard");
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/salvage.script");
        const game::World& world = session.world();
        session.run_until(1000);
        CHECK(mission_global(session.capture(), "gUpdates") == "gUpdates = int 20");
        // Each call tracing what the one a tick before traced is taken out of the trace.
        CHECK(with_word(world.trace, "Salvage::Update").size() == 2);
        CHECK(with_word(world.trace, "Salvage::GetMissionState").size() == 2);
        session.issue("Fail", "puller", 0, 0, 2000);
        session.run_until(5000);
        CHECK(world.now_ms == 2050);
        CHECK(session.outcome() == game::Outcome::failed);
        CHECK(lines_from(world, world.trace.size() - 7) == std::vector<std::string>{
                  "2.050 enter Salvage::GetMissionState() [load 4]",
                  "2.050 return Salvage::GetMissionState = 2",
                  "2.050 mission failed at 2.050 s; no tick runs after it",
                  "2.050 enter Salvage::GetFailReason() [load 4]",
                  "2.050 return Salvage::GetFailReason = 'TOO_LATE'",
                  "2.050 enter Salvage::GetFailComment() [load 4]",
                  "2.050 return Salvage::GetFailComment = 'RESCUE_FAIL'",
              });
        CHECK(session.capture().find("mission load 4 'Salvage' failed\n") != std::string::npos);
        CHECK_FALSE(session.score().has_value());
        CHECK(session.frame(std::chrono::milliseconds(100)) == 0);
        CHECK_FALSE(session.failed());
    }
    SECTION("a success is scored, and GetSuccessComment called with the scoring") {
        game::Session session({root.path}, salvage_yard(), "yard");
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/salvage.script");
        session.issue("Succeed", "puller", 0, 0, 1000);
        session.run_until(3000);
        CHECK(session.world().now_ms == 1050);
        CHECK(session.outcome() == game::Outcome::succeeded);
        // The yard's table is all zeros, as on freeplay maps: every mean is over no factor.
        CHECK(lines_from(session.world(), session.world().trace.size() - 5) ==
              std::vector<std::string>{
                  "1.050 mission succeeded at 1.050 s; no tick runs after it",
                  "1.050 score: injuries 0.000 in 0..0 factor 0 rates 1.000, deaths 0.000 in 0..0 factor 0 rates 1.000, burnt houses 0.000 in 0..0 factor 0 rates 1.000, burnt vehicles 0.000 in 0..0 factor 0 rates 1.000, burnt objects 0.000 in 0..0 factor 0 rates 1.000, minutes 0.018 in 0..0 factor 0 rates 0.000, budget 0.000 in 0..0 factor 0 rates 1.000",
                  "1.050 score 100: efficiency 1.000, time 0.000, budget 1.000, things 1.000, persons 1.000",
                  "1.050 enter Salvage::GetSuccessComment(efficiency 1.000) [load 4]",
                  "1.050 return Salvage::GetSuccessComment = 'RESCUE_DONE'",
              });
        CHECK(session.score() == 100);
        CHECK(session.capture().find("mission load 4 'Salvage' succeeded score 100\n") != std::string::npos);
    }
    SECTION("a mission whose Start failed is not asked") {
        game::Session session({root.path}, salvage_yard(), "yard");
        session.load_mission("mod:Scripts/Game/Mission/stalled.script");
        session.run_until(1000);
        CHECK(with_word(session.world().trace, "not called after its Start failed: Stalled::Update, GetMissionState").size() == 1);
        CHECK(with_word(session.world().trace, "Stalled::GetMissionState()").empty());
        CHECK(session.outcome() == game::Outcome::running);
    }
}

// Written for this test: a mission that spends 500 of its budget in Start, rates itself at half
// and keeps the scoring GetSuccessComment receives. The yard's table weighs injuries, deaths, burnt
// objects, minutes and budget; one person wounded and one killed make two injuries and a death.
TEST_CASE("A success is scored by the map's table and the mission's GetRating, and GetSuccessComment reads the scoring") {
    const Root root("openem4-game-score");
    prepare_salvage(root);
    put(root, "Specs/campaign.xml", "<campaign><mission name=\"YARD\" index=\"3\" budget=\"5000\" map=\"yard\" /></campaign>");
    root.write("Game/Mission/graded.script", R"(
float gResults[5];
object Graded : MissionScript
{
	void Start() { Mission::SetMoney(Mission::GetMoneyLeft() - 500); }
	MissionState GetMissionState()
	{
		if (Mission::TimerIsStarted("succeed")) return MISSION_SUCCEEDED;
		return MISSION_RUNNING;
	}
	float GetRating() { return 0.5f; }
	const char *GetSuccessComment(Mission::MissionScoring *scoring)
	{
		gResults[0] = scoring->Efficiency;
		gResults[1] = scoring->TimeResult;
		gResults[2] = scoring->BudgetResult;
		gResults[3] = scoring->ThingsResult;
		gResults[4] = scoring->PersonResult;
		return Mission::GetDefaultCommentForEfficiency(scoring->Efficiency);
	}
};
)");
    content::E4mMap map = salvage_yard();
    map.scoring = {.injuries = {0, 4, 20}, .deaths = {0, 2, 30}, .burnt_objects = {0, 10, 10}, .minutes = {0, 2, 20}, .budget = {0, 2000, 20}};
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/graded.script");
    session.issue("Wound", "puller", "runner", 1000);
    session.issue("Slay", "puller", "medic", 1000);
    session.issue("Succeed", "puller", 0, 0, 59950);
    session.run_until(70000);
    REQUIRE(session.outcome() == game::Outcome::succeeded);
    // Weighted, the rows give 0.6 of their factors; the mission's rating halves it.
    CHECK(lines_from(session.world(), session.world().trace.size() - 6) ==
          std::vector<std::string>{
              "60.000 enter Graded::GetRating() [load 4]",
              "60.000 return Graded::GetRating = 0.500",
              "60.000 score: injuries 2.000 in 0..4 factor 20 rates 0.500, deaths 1.000 in 0..2 factor 30 rates 0.500, burnt houses 0.000 in 0..0 factor 0 rates 1.000, "
              "burnt vehicles 0.000 in 0..0 factor 0 rates 1.000, burnt objects 0.000 in 0..10 factor 10 rates 1.000, minutes 1.000 in 0..2 factor 20 rates 0.500, "
              "budget 500.000 in 0..2000 factor 20 rates 0.750",
              "60.000 score 30: efficiency 0.300, time 0.500, budget 0.750, things 1.000, persons 0.500",
              "60.000 enter Graded::GetSuccessComment(efficiency 0.300) [load 4]",
              "60.000 return Graded::GetSuccessComment = 'SUPERV_RES04A'",
          });
    CHECK(session.score() == 30);
    CHECK(session.capture().find("mission load 4 'Graded' succeeded score 30\n") != std::string::npos);
    CHECK_FALSE(session.failed());
}

TEST_CASE("The mission asks the player a question, reads what the HUD shows, and refuses commands and places to send a unit to") {
    const Root root("openem4-game-lesson");
    root.write("Game/Command/walk.script", orders);
    root.write("Game/Mission/lesson.script", R"(
bool gAsked;
bool gAgreed;
bool gOpen;
bool gChosen;
bool gAiming;
bool gWalking;
int gCrew;
object Lesson : MissionScript
{
	void Start() { Mission::StartSingleTimer("ask", 1.f); }
	void OnTimer(const char *timer, float time)
	{
		if (timer == "ask") ScriptInterface::ShowNotice("ID_LESSON");
		if (timer == "ask") Mission::StartIntervalTimer("look", 1.f);
		if (timer != "look") return;
		gAsked = ScriptInterface::NoticeIsHidden();
		gAgreed = ScriptInterface::DidUserHitOK();
		gOpen = ScriptInterface::IsFireDepartmentWindowOpen();
		gChosen = ScriptInterface::IsFireDepartmentVehicleSelected("RW");
		gCrew = ScriptInterface::GetNumVehicleCrewMembersAdded();
		gAiming = ScriptInterface::GetOrderTargetMode();
		gWalking = ScriptInterface::IsCurrentCommand("walk");
	}
	bool OnCheckCommand(const char *cmd, GameObject *caller, Actor *target) { return cmd != "Errand"; }
	bool OnCheckSendToTarget(Vector *pos) { return pos->x < 100.f; }
};
)");
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/lesson.script");
    const auto kept = [&](std::string_view name) { return global(session.capture(), name); };

    session.answer_notice(true);
    session.run_until(900);
    CHECK(with_word(session.world().trace, "nothing is asked").size() == 1);
    session.run_until(2000);
    CHECK(session.notice() == "ID_LESSON");
    CHECK(kept("gAsked") == "gAsked = false");
    CHECK(kept("gOpen") == "gOpen = false");

    session.set_hud({.fire_department = true, .aiming = true, .unit = "RW", .crew = 2, .command = "Walk"});
    session.answer_notice(true);
    session.run_until(3000);
    CHECK(session.notice().empty());
    for (const char* line : {"gAsked = true", "gAgreed = true", "gOpen = true", "gChosen = true", "gCrew = int 2", "gAiming = true", "gWalking = true"}) {
        CHECK(kept(std::string_view(line).substr(0, std::string_view(line).find(' '))) == line);
    }

    issue_now(session, "Errand", "walker", 0, 0);
    CHECK(session.world().trace.back() == "3.000 refused: the mission does not allow Errand");
    CHECK(queue(session, "walker").empty());
    issue_now(session, "Walk", "walker", 50, 0);
    CHECK(queue(session, "walker").size() == 1);
    CHECK(session.sends_to(50, 0));
    CHECK_FALSE(session.sends_to(150, 0));
    CHECK_FALSE(session.failed());
}

TEST_CASE("What the HUD shows reads back from its text") {
    const game::HudState hud{.objectives = true, .equipment = true, .unit = "DLK", .crew = 3, .command = "MoveTo"};
    CHECK(game::to_text(hud) == "objectives,equipment,unit=DLK,crew=3,command=MoveTo");
    CHECK(game::to_text(game::read_hud(game::to_text(hud))) == game::to_text(hud));
    CHECK(game::to_text(game::read_hud("none")) == "none");
}

// Written for this test: a campaign whose file order is not its order, with the tutorial between
// the first two missions and a final mission after them, each a map that is the salvage yard.
TEST_CASE("A campaign mission that succeeds leads to the next by order, its score kept, and a failure to none") {
    const Root root("openem4-game-campaign");
    prepare_salvage(root);
    put(root, "Specs/campaign.xml",
        "<campaign>\n"
        "<mission index=\"3\" order=\"0\" budget=\"5000\" map=\"first\" script=\"mod:Scripts/Game/Mission/salvage.script\" />\n"
        "<mission index=\"9\" order=\"7\" final=\"1\" budget=\"0\" map=\"last\" script=\"mod:Scripts/Game/Mission/salvage.script\" />\n"
        "<mission index=\"4\" order=\"2\" hasCampaign=\"1\" budget=\"3000\" map=\"second\" script=\"mod:Scripts/Game/Mission/salvage.script\" />\n"
        "<mission index=\"21\" order=\"1\" tutorial=\"1\" budget=\"5000\" map=\"lesson\" script=\"mod:Scripts/Game/Mission/salvage.script\" />\n"
        "</campaign>");
    CHECK(content::first_mission(std::vector{root.path})->index == 3);
    CHECK(content::opening_mission(std::vector{root.path})->index == 21);
    game::Session session({root.path}, salvage_yard(), "first");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/salvage.script");
    const game::World& world = session.world();

    SECTION("a success leads past the tutorial to the next by order, and the final mission to none") {
        CHECK_FALSE(session.next_mission().has_value());
        CHECK(world.trace.back() == "0.000 campaign: mission 3 has not ended");
        session.issue("Succeed", "puller", 0, 0, 1000);
        session.run_until(2000);
        const std::optional<content::CampaignMission> second = session.next_mission();
        REQUIRE(second.has_value());
        CHECK((second->index == 4 && second->map == "second" && second->script == "mod:Scripts/Game/Mission/salvage.script"));
        CHECK(lines_from(world, world.trace.size() - 2) == std::vector<std::string>{
                  "1.050 campaign: mission 4 follows mission 3, which scored 100",
                  "1.050 campaign: the part of the campaign before mission 4 (Specs/campaign_params.xml) is not played",
              });
        // Nothing but the scores carries over: the next mission has its own budget.
        session.load_world({root.path}, salvage_yard(), second->map);
        session.load_commands();
        session.load_mission(second->script);
        CHECK(with_word(world.trace, "0.000 campaign mission 4: money 3000").size() == 1);
        CHECK(world.money == 3000);
        CHECK(session.outcome() == game::Outcome::running);
        CHECK(session.progress() == std::map<std::uint32_t, std::int32_t>{{3, 100}});

        session.issue("Succeed", "puller", 0, 0, 1000);
        session.run_until(2000);
        const std::optional<content::CampaignMission> last = session.next_mission();
        REQUIRE(last.has_value());
        CHECK(last->index == 9);
        CHECK(world.trace.back() == "1.050 campaign: mission 9 follows mission 4, which scored 100");
        session.load_world({root.path}, salvage_yard(), last->map);
        session.load_commands();
        session.load_mission(last->script);
        session.issue("Succeed", "puller", 0, 0, 1000);
        session.run_until(2000);
        CHECK_FALSE(session.next_mission().has_value());
        CHECK(world.trace.back() == "1.050 campaign: mission 9 is the campaign's last (final)");
        CHECK(session.progress() == std::map<std::uint32_t, std::int32_t>{{3, 100}, {4, 100}, {9, 100}});
    }
    SECTION("the tutorial leads to the first mission, whatever its order, and has no score") {
        session.load_world({root.path}, salvage_yard(), "lesson");
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/salvage.script");
        session.issue("Succeed", "puller", 0, 0, 1000);
        session.run_until(2000);
        CHECK(session.tutorial());
        const std::optional<content::CampaignMission> first = session.next_mission();
        REQUIRE(first.has_value());
        CHECK(first->index == 3);
        CHECK(world.trace.back() == "1.050 campaign: mission 3 follows mission 21, the tutorial");
        CHECK(session.progress().empty());
    }
    SECTION("a failure leads to none") {
        session.issue("Fail", "puller", 0, 0, 1000);
        session.run_until(2000);
        CHECK_FALSE(session.next_mission().has_value());
        CHECK(world.trace.back() == "1.050 campaign: mission 3 failed; its summary offers to repeat it or to leave for the main menu");
        CHECK(session.progress().empty());
    }
}

TEST_CASE("Objectives, the cutscene, the rain and the default logic are the level's and read back, a failed callback keeps what it did to them, and a timer is found by its exact name") {
    const Root root("openem4-game-level");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    const std::size_t before = world.trace.size();
    issue_now(session, "Plan", "puller", 0, 0);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(lines_from(world, before, false), "objective") == std::vector<std::string>{"objective 'SAVE' added, 'OBJ_SAVE', 'OBJ_SAVED'",
                                                                                               "objective 'GUARD' added, '', ''", "objective 'SAVE' accomplished"});
    CHECK(with_word(lines_from(world, before, false), "cutscene") == std::vector<std::string>{"cutscene starts"});
    CHECK(with_word(lines_from(world, before, false), "rain") == std::vector<std::string>{"rain intensity 0.500", "rain hidden"});
    std::string capture = session.capture();
    for (const char* kept : {"gHas = true", "gDone = false", "gAll = true", "gRunning = true", "gStarted = true", "gOther = false", "gPositive = true", "gNegative = false"}) {
        CHECK(orders_global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    // The rain a map starts with reads 0.199, as on the original.
    CHECK(orders_global(capture, "gRain") == "gRain = float 3e4bc6a8");
    CHECK(capture.find("objective 'SAVE' 'OBJ_SAVE' 'OBJ_SAVED' accomplished\nobjective 'GUARD' '' '' open\ncutscene running\nrain 3f000000 hidden\nmission updates on pause\n") !=
          std::string::npos);
    const std::size_t again = world.trace.size();
    issue_now(session, "PlanTwice", "puller", 0, 0);
    CHECK(with_word(lines_from(world, again, false), "objective 'SAVE' was added already").size() == 1);
    CHECK_FALSE(session.failed());
    issue_now(session, "Finish", "puller", 0, 0);
    capture = session.capture();
    CHECK(orders_global(capture, "gAll") == "gAll = true");
    CHECK(orders_global(capture, "gRunning") == "gRunning = false");
    issue_now(session, "PlanBadly", "puller", 0, 0);
    CHECK(session.failed());
    CHECK(session.capture().find("objective 'LATE' '' '' open\ncutscene running\nrain 3f800000 ") != std::string::npos);
}

// What the original counts is not established (probe 39); the tests pin what session.cpp states.
TEST_CASE("Counters count persons by role now, those injured and dead, and the injuries and deaths since the map loaded, those of a failed callback too") {
    const Root root("openem4-game-person-counters");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    const auto counts = [&] {
        issue_now(session, "Count", "puller", 0, 0);
        REQUIRE_FALSE(session.failed());
        return orders_global(session.capture(), "gCounts");
    };
    // Persons, civilians, squads, animals, injured persons, dead animals, civil deaths, civil
    // injuries, person deaths, contaminated persons, squad vehicles and objects. The fire yard's
    // prototypes give no roles but the bystander's (civilian) and the firefighter's (squad).
    CHECK(counts() == "gCounts = [int 6, int 3, int 2, int 1, int 1, int 1, int 0, int 0, int 0, int 0, int 1, int 1]");
    issue_now(session, "Slay", "puller", "runner");
    issue_now(session, "Wound", "puller", "leaver");
    CHECK(counts() == "gCounts = [int 6, int 3, int 2, int 1, int 2, int 1, int 1, int 2, int 1, int 0, int 1, int 1]");
    issue_now(session, "SlayBadly", "puller", "leaver");
    CHECK(session.failed());
    issue_now(session, "Count", "puller", 0, 0);
    CHECK(orders_global(session.capture(), "gCounts") == "gCounts = [int 6, int 3, int 2, int 1, int 1, int 1, int 2, int 2, int 2, int 0, int 1, int 1]");
}

TEST_CASE("A person flees along its escape path, kept at the end of one a script kept from deleting and deleted at the end of another; highlights are traced when they change") {
    const Root root("openem4-game-flee");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    const std::size_t before = world.trace.size();
    session.issue("Flee", "runner", 0, 0, 1000);
    session.issue("Leave", "leaver", 0, 0, 1000);
    session.issue("Panic", "puller", 0, 0, 1000);
    session.issue("Mark", "puller", "plank", 1000);
    session.run_until(6000);
    REQUIRE_FALSE(session.failed());
    CHECK(orders_global(session.capture(), "gCount") == "gCount = int 1");
    // 400 units at 2 x 50 units a second.
    std::vector<std::string> lines;
    for (const std::string& line : lines_from(world, before)) {
        if (line.find(" issue ") == std::string::npos && line.find(" enter ") == std::string::npos && line.find(" return ") == std::string::npos) lines.push_back(line);
    }
    CHECK(lines == std::vector<std::string>{
              "1.000 path 'Escape' keeps what reaches its end",
              "1.000 escape path of #805 'runner' 'Escape'",
              "1.000 flee #805 'runner' along 'Escape' from (0.00, 1000.00, -782.00)",
              "1.000 escape path of #806 'leaver' 'Exit'",
              "1.000 flee #806 'leaver' along 'Exit' from (0.00, 1500.00, -782.00)",
              "1.000 flee #803 'puller': it has no escape path",
              "1.000 highlight #801 'plank'",
              "5.000 path end #805 'runner' 'Escape': stops",
              "5.000 path end #806 'leaver' 'Exit'",
              "5.000 delete #806 'leaver'",
          });
    CHECK(position(session, "runner") == game::Vec3{400, 1000, -782});
    const std::string capture = session.capture();
    CHECK(capture.find("'runner' 'mod:Prototypes/bystander.e4p' at 43c80000 447a0000 c4438000 class 9 role 1 escape path 'Escape' fleeing commands") != std::string::npos);
    CHECK(capture.find("'plank' 'mod:Prototypes/crate.e4p' at 00000000 00000000 c4438000 highlighted flags") != std::string::npos);
    CHECK(capture.find("path 0 keeps at end\n") != std::string::npos);
    issue_now(session, "Unmark", "puller", "plank");
    CHECK(with_word(world.trace, "take the highlight off").size() == 1);
    issue_now(session, "Calm", "runner", 0, 0);
    CHECK(with_word(world.trace, "stop fleeing #805 'runner': it runs on to the end of its path").size() == 1);
    issue_now(session, "Lost", "runner", 0, 0);
    CHECK(with_word(world.trace, "no path is named 'Nowhere'").size() == 1);
}

namespace {
// Written for these tests: a train drawing waggons along paths, an action that holds its owner, an
// animation played once, a vehicle's squad, a particle effect started and stopped, an object on a
// path and an open house's doors. Each Badly command does what the one before it does and then
// fails.
constexpr std::string_view rail_orders = R"(
bool gEnded;
bool gSwitching;
int gDoor;
object Couple : CommandScript { Couple() { SetValidTargets(ACTOR_VEHICLE | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Caller); GameObject w(Target); v.AddTrainWaggon(&w); } };
object CoupleBadly : CommandScript { CoupleBadly() { SetValidTargets(ACTOR_VEHICLE | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Caller); GameObject w(Target); v.AddTrainWaggon(&w); Caller->PushActionFly(ACTION_APPEND); } };
object Ride : CommandScript { Ride() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionUsePath(ACTION_NEWLIST, "Rails", 0.f); } };
object RideBadly : CommandScript { RideBadly() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionUsePath(ACTION_NEWLIST, "Nowhere", 0.f); } };
object Hold : CommandScript { Hold() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionNOP(ACTION_NEWLIST); } };
object Free : CommandScript { Free() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionWait(ACTION_REPLACEFIRST, 1.f); } };
object Cough : CommandScript { Cough() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionInterruptAnim(ACTION_INSERT, "cough"); } };
object Yodel : CommandScript { Yodel() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionInterruptAnim(ACTION_INSERT, "yodel"); } };
object AskAnim : CommandScript { AskAnim() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gSwitching = Caller->IsCurrentAction("EActionInterruptAnim"); } };
object Board : CommandScript { Board() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); Person p(Caller); v.AddSquad(&p); } };
object BoardBadly : CommandScript { BoardBadly() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); Person p(Caller); v.AddSquad(&p); Caller->PushActionFly(ACTION_APPEND); } };
object Alight : CommandScript { Alight() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); Person p(Caller); v.RemovePassenger(&p); } };
object Scrap : CommandScript { Scrap() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionDeleteOwner(ACTION_NEWLIST); } };
object Spark : CommandScript { Spark() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.StartParticleEffect(); } };
object Quench : CommandScript { Quench() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.StopParticleEffect(); } };
object AskSpark : CommandScript { AskSpark() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); gEnded = o.HasParticleEffectEnded(); } };
object Drift : CommandScript { Drift() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetObjectPath("Drift"); } };
object Open : CommandScript { Open() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); gDoor = h.GetChildID(1); h.OpenDoor(gDoor); } };
object Shut : CommandScript { Shut() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); h.CloseDoor(h.GetChildID(1)); } };
object Knock : CommandScript { Knock() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); h.OpenDoor(11); } };
object Third : CommandScript { Third() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); gDoor = h.GetChildID(2); } };
)";

constexpr const char* rail_commands[]{"Couple", "CoupleBadly", "Ride", "RideBadly", "Hold", "Free", "Cough", "Yodel", "AskAnim", "Board", "BoardBadly", "Alight", "Scrap",
                                      "Spark", "SparkBadly", "Quench", "AskSpark", "Drift", "Open", "OpenBadly", "Shut", "Knock", "Third"};

// As mission 5's: at the end of Rails the train goes on along Spur and stays where Rails ends
// until then; the end of any other path is left to the path.
constexpr std::string_view rail_mission = R"(
const char NAME_RAILS[] = "Rails";
int gEnds;
object Rails : MissionScript
{
	Rails() { gEnds = 0; }
	PathFinishedAction OnPathFinished(const char *Path, GameObject *Obj)
	{
		gEnds = gEnds + 1;
		switch (Path)
		{
			case NAME_RAILS:
				Obj->PushActionUsePath(ACTION_APPEND, "Spur", 0.f);
				return PATH_STOP;
		}
		return PATH_DEFAULT;
	}
};
)";

// An E4P element: its children, then its integer and text attributes, as fire_file writes them.
struct Element {
    std::string name;
    std::vector<Element> children;
    std::vector<std::pair<std::string, std::variant<std::int32_t, std::string>>> attributes;
};
std::string element_file(std::string_view logical, const Element& root) {
    std::string out;
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto text = [&](std::string_view value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const char c : value) out += {c, '\0'};
    };
    const std::function<void(const Element&)> write = [&](const Element& element) {
        u32(1);
        text(element.name);
        u32(static_cast<std::uint32_t>(element.children.size()));
        for (const Element& child : element.children) write(child);
        u32(static_cast<std::uint32_t>(element.attributes.size()));
        for (const auto& [name, value] : element.attributes) {
            text(name);
            if (const auto* number = std::get_if<std::int32_t>(&value)) {
                u32(1);
                u32(static_cast<std::uint32_t>(*number));
            } else {
                u32(4);
                text(std::get<std::string>(value));
            }
        }
    };
    text(logical);
    u32(1);
    write(root);
    return out;
}

// A .vmo file of one bone and the animations given with their frames' times.
std::string animation_file(const std::vector<std::pair<std::string, std::vector<std::uint32_t>>>& animations) {
    std::string out;
    const auto u16 = [&](std::uint16_t value) {
        for (int i = 0; i < 2; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    const auto u32 = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(value >> (8 * i)));
    };
    std::uint32_t frames = 0;
    for (const auto& animation : animations) frames += static_cast<std::uint32_t>(animation.second.size());
    out += "VMOT";
    u16(0x143);
    u16(static_cast<std::uint16_t>(animations.size()));
    u32(frames);
    u32(1);
    for (const auto& [name, times] : animations) {
        out += name;
        out.append(18, '\0');
        u16(static_cast<std::uint16_t>(times.size()));
        u16(1);
        out.append(24 * times.size(), '\0');
        for (const std::uint32_t time : times) u32(time);
        out.append(24 * times.size(), '\0');
        out += "root";
        out.push_back('\0');
        for (std::size_t frame = 0; frame < times.size(); ++frame) {
            for (const float value : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f}) u32(std::bit_cast<std::uint32_t>(value));
        }
    }
    return out;
}

// Two layers: a burst of three particles from 0.5 s at two a second, each living 1 to 2 s, and a
// continuous one whose particles live 1.5 to 2.5 s.
constexpr std::string_view spark_effect = R"(<?xml version="1.0" ?>
<effect version="0.1">
    <layer>
        <birthrate value="2" />
        <radius x="0" y="0" z="0" />
        <speed start="4" end="2" variation="0" />
        <direction x="0" y="0" z="1" vx="0" vy="0" vz="0" />
        <gravity x="0" y="0" z="-10" />
        <size start="3" startvariation="0" end="5" endvariation="0" />
        <lifetime time="1.5" variation="0.5" />
        <startcolor r="255" g="128" b="0" a="255" />
        <endcolor r="255" g="0" b="0" a="0" />
        <maxparticles count="3" />
        <blending mode="0" />
        <TexName TexName="mod:Emitters/spark.dds" />
        <Type Type="0" />
        <Enabled Enabled="1" />
        <delay time="0.5" />
        <center x="0" y="0" z="0" />
    </layer>
    <layer>
        <birthrate value="10" />
        <radius x="0" y="0" z="0" />
        <speed start="4" end="2" variation="0" />
        <direction x="0" y="0" z="1" vx="0" vy="0" vz="0" />
        <gravity x="0" y="0" z="0" />
        <size start="3" startvariation="0" end="5" endvariation="0" />
        <lifetime time="2" variation="-0.5" />
        <startcolor r="255" g="128" b="0" a="255" />
        <endcolor r="255" g="0" b="0" a="0" />
        <maxparticles count="20" />
        <blending mode="0" />
        <TexName TexName="mod:Emitters/spark.dds" />
        <Type Type="1" />
        <Enabled Enabled="1" />
        <delay time="0" />
        <center x="0" y="0" z="0" />
    </layer>
</effect>
)";

// The units root with the scripts above, a particle effect object, an open house whose prototype
// lists two beds and then the doors 21 and 22, and the persons' animations with a cough of 0.6 s.
void prepare_rails(const Root& root) {
    prepare_units(root);
    root.write("Game/Command/rails.script", rail_orders);
    root.write("Game/Mission/rails.script", rail_mission);
    put(root, "Prototypes/spark.e4p", element_file("mod:Prototypes/spark.e4p", {"Prototype", {}, {{"ModelName", std::string("spark")}, {"isparticle", 1}}}));
    put(root, "Emitters/spark.xml", spark_effect);
    const Element beds{"Children", {{"Child", {}, {{"ID", 11}}}, {"Child", {}, {{"ID", 12}}}}, {}};
    const Element doors{"Doors", {{"Child", {}, {{"ID", 21}}}, {"Child", {}, {{"ID", 22}}}}, {}};
    put(root, "Prototypes/tent.e4p", element_file("mod:Prototypes/tent.e4p", {"Prototype", {beds, doors}, {}}));
    put(root, "Models/Persons/adult_anim.vmo", animation_file({{"BindPose", {1}}, {"Cough", {300, 300, 1}}}));
}

// A train at the start of Rails, which runs 2,000 units east at 4 path units a second and keeps
// what reaches its end, with a waggon 300 units behind it and a second turned the other way 300
// units behind that; Spur, which runs 1,000 units north from Rails' end and deletes what reaches
// its end; a crate at the start of Drift, which runs east through a bystander; a person walking
// Walkway; a person who coughs; a vehicle with a person beside it; a particle effect and an open
// house. IDs from 801.
content::E4mMap rail_yard() {
    content::E4mMap map = fire_yard({{8, "train", "van", 0},
                                     {8, "waggon", "van", -300},
                                     {8, "tender", "van", -600},
                                     {2, "crate", "crate", 0, -1000},
                                     {16, "blocker", "bystander", 500, -1000},
                                     {16, "holder", "bystander", 0, 1000},
                                     {16, "cougher", "bystander", -1000, 1000},
                                     {8, "carrier", "van", -1000, 2000},
                                     {16, "crew", "bystander", -1000, 2200},
                                     {2, "spark", "spark", 1000, 2000},
                                     {8192, "tent", "tent", 0, 3000}});
    for (content::E4mObject& object : map.objects) object.commands.assign(std::begin(rail_commands), std::end(rail_commands));
    map.objects[2].rotation = {-1, 0, 0, 0, -1, 0, 0, 0, 1};
    map.objects[5].path = "Walkway";
    const auto path = [](std::string name, std::vector<std::array<float, 3>> points, float speed, bool deletes) {
        content::E4mPath made{};
        made.name = std::move(name);
        made.mode = content::PathMode::forward;
        made.points = std::move(points);
        made.lane_offsets = {0};
        made.speed = speed;
        made.delete_at_end = deletes;
        return made;
    };
    map.paths = {path("Rails", {{0, 0, -782}, {2000, 0, -782}}, 4, false), path("Spur", {{2000, 0, -782}, {2000, 1000, -782}}, 4, true),
                 path("Drift", {{0, -1000, -782}, {1000, -1000, -782}}, 2, false), path("Walkway", {{0, 1000, -782}, {2000, 1000, -782}}, 2, false)};
    return map;
}

// The capture's line for an object, without its actions.
std::string entity_line(const std::string& capture, std::string_view name) {
    const std::size_t at = capture.find(" '" + std::string(name) + "' 'mod:");
    if (at == std::string::npos) return {};
    const std::size_t start = capture.rfind('\n', at) + 1;
    return capture.substr(start, capture.find('\n', at) - start);
}
}

// None of these rules is observed in the original (probe 50); the tests pin what world.hpp and
// session.cpp state.
TEST_CASE("A train draws its waggons along a path at their gaps, the mission keeps it at one path's end and sends it along another that deletes it and leaves them, and a failed callback keeps a coupling") {
    const Root root("openem4-game-rails");
    prepare_rails(root);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/rails.script");
    const game::World& world = session.world();
    issue_now(session, "CoupleBadly", "train", "waggon");
    CHECK(session.failed());
    issue_now(session, "Couple", "train", "tender");
    CHECK(with_word(world.trace, "couple ") == std::vector<std::string>{"0.000 couple #802 'waggon' to #801 'train' behind #801 'train' at 300.00 units",
                                                                        "0.000 couple #803 'tender' to #801 'train' behind #802 'waggon' at 300.00 units, facing away"});
    issue_now(session, "Couple", "train", "waggon");
    CHECK(with_word(world.trace, "#802 'waggon' is coupled to #801 'train' already").size() == 1);
    issue_now(session, "Couple", "waggon", "crate");
    CHECK(with_word(world.trace, "#802 'waggon' is a waggon of #801 'train'").size() == 1);
    std::string capture = session.capture();
    CHECK(entity_line(capture, "train").find(" draws 2 gap " + bits_of(300) + " draws 3 gap " + bits_of(300) + " reversed commands") != std::string::npos);
    CHECK(entity_line(capture, "waggon").find(" waggon of 1 commands") != std::string::npos);
    issue_now(session, "RideBadly", "train", 0, 0);
    CHECK(with_word(world.trace, "no path is named 'Nowhere'").size() == 1);
    const std::size_t start = world.trace.size();
    session.issue("Ride", "train", 0, 0, 1000);
    session.run_until(6050);
    // 4 path units of 50 units a second.
    CHECK(position(session, "train")[0] == 1000);
    CHECK(position(session, "waggon")[0] == 700);
    CHECK(position(session, "tender")[0] == 400);
    capture = session.capture();
    CHECK(entity_line(capture, "waggon").find(" facing 3f800000 80000000 ") != std::string::npos);
    CHECK(entity_line(capture, "tender").find(" facing bf800000 00000000 ") != std::string::npos);
    CHECK(capture.find("action 1 use path 'Rails' speed 00000000 forward next 1 started 1050 from ") != std::string::npos);
    session.run_until(20000);
    std::vector<std::string> lines;
    for (const std::string& line : lines_from(world, start)) {
        if (line.find("OnPathFinished") != std::string::npos || line.find("path end") != std::string::npos || line.find("use path") != std::string::npos ||
            line.find("delete") != std::string::npos || line.find("uncouple") != std::string::npos)
            lines.push_back(line);
    }
    CHECK(lines == std::vector<std::string>{
                       "1.000 push #801 'train' action 1 use path 'Rails' speed 0.00 newlist queue [1]",
                       "1.050 start #801 'train' action 1 use path 'Rails' speed 0.00",
                       "11.050 finish #801 'train' action 1 use path",
                       "11.050 enter Rails::OnPathFinished('Rails', #801 'train') [load 4]",
                       "11.050 push #801 'train' action 2 use path 'Spur' speed 0.00 append queue [2]",
                       "11.050 return Rails::OnPathFinished = 3",
                       "11.050 path end #801 'train' 'Rails': stops (PATH_STOP)",
                       "11.100 start #801 'train' action 2 use path 'Spur' speed 0.00",
                       "16.100 finish #801 'train' action 2 use path",
                       "16.100 enter Rails::OnPathFinished('Spur', #801 'train') [load 4]",
                       "16.100 return Rails::OnPathFinished = 0",
                       "16.100 path end #801 'train' 'Spur'",
                       "16.100 delete #801 'train'",
                       "16.100 uncouple #803 'tender' from #801 'train': the train was deleted",
                       "16.100 uncouple #802 'waggon' from #801 'train': the train was deleted",
                       "20.000 enter Rails::OnPathFinished('Walkway', #806 'holder') [load 4]",
                       "20.000 return Rails::OnPathFinished = 0",
                       "20.000 path end #806 'holder' 'Walkway': stops",
                   });
    // The holder's path ends too, and the mission hears of it.
    CHECK(global(session.capture(), "gEnds") == "gEnds = int 3");
    CHECK(position(session, "waggon") != position(session, "tender"));
}

TEST_CASE("An action that does nothing holds a person off its path until another replaces it, and an animation played once is EActionInterruptAnim for its frames' time") {
    const Root root("openem4-game-hold");
    prepare_rails(root);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Hold", "holder", 0, 0, 1000);
    session.run_until(3000);
    // Walkway's 2 path units are 100 units a second.
    CHECK(position(session, "holder")[0] == 100);
    CHECK(session.capture().find("action 1 nothing started 1050 from ") != std::string::npos);
    session.issue("Free", "holder", 0, 0, 3000);
    session.run_until(5000);
    CHECK(with_word(world.trace, "#806 'holder' action ") == std::vector<std::string>{"1.000 push #806 'holder' action 1 nothing newlist queue [1]",
                                                                                     "1.050 start #806 'holder' action 1 nothing",
                                                                                     "3.000 push #806 'holder' action 2 wait 1.000 s replacefirst queue [2]",
                                                                                     "3.000 finish #806 'holder' action 1 nop: replaced",
                                                                                     "4.050 finish #806 'holder' action 2 wait"});
    CHECK(position(session, "holder")[0] == 195);

    session.issue("Cough", "cougher", 0, 0, 5950);
    session.issue("AskAnim", "cougher", 0, 0, 6550);
    session.run_until(6550);
    CHECK(global(session.capture(), "gSwitching") == "gSwitching = true");
    session.issue("AskAnim", "cougher", 0, 0, 6650);
    session.run_until(6650);
    CHECK(global(session.capture(), "gSwitching") == "gSwitching = false");
    // Two frames of 0.3 s and the last of 1 ms, the name compared without case.
    CHECK(with_word(world.trace, "#807 'cougher' action ") == std::vector<std::string>{"5.950 push #807 'cougher' action 3 play 'cough' for 0.601 s insert queue [3]",
                                                                                      "6.000 start #807 'cougher' action 3 play 'cough' for 0.601 s",
                                                                                      "6.650 finish #807 'cougher' action 3 interrupt anim"});
    const std::string before = session.capture();
    issue_now(session, "Yodel", "cougher", 0, 0);
    CHECK(with_word(world.trace, "#807 'cougher' has no animation 'yodel'").size() == 1);
    CHECK(session.capture() == before);
}

TEST_CASE("A vehicle carries a person as its squad outside its seats, takes it along and deletes it with itself, and a failed callback keeps the boarding") {
    const Root root("openem4-game-squad");
    prepare_rails(root);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "BoardBadly", "crew", "carrier");
    CHECK(session.failed());
    CHECK(with_word(world.trace, "(AddSquad)") == std::vector<std::string>{"0.000 enter #809 'crew' into #808 'carrier' (AddSquad): squad 1"});
    std::string capture = session.capture();
    CHECK(entity_line(capture, "crew").find(" inside 8 squad commands") != std::string::npos);
    CHECK(capture.find("  occupants passengers transports squad 9\n") != std::string::npos);
    issue_now(session, "Board", "crew", "carrier");
    CHECK(with_word(world.trace, "#809 'crew' is inside #808 'carrier' already").size() == 1);
    issue_now(session, "Alight", "crew", "carrier");
    CHECK(with_word(world.trace, "#809 'crew' is not a passenger of #808 'carrier'").size() == 1);
    session.move("carrier", -1000, 0, 1000);
    session.run_until(3000);
    CHECK(position(session, "crew") == position(session, "carrier"));
    issue_now(session, "Scrap", "carrier", 0, 0);
    session.run_until(3050);
    CHECK(with_word(world.trace, "delete #809 'crew'").size() == 1);
}

TEST_CASE("A particle effect with a continuous layer has ended while a script has stopped it, and started again runs on from where it was") {
    const Root root("openem4-game-spark");
    prepare_rails(root);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    const auto ended = [&](std::int64_t at) {
        session.issue("AskSpark", "crew", "spark", at);
        session.run_until(at);
        return global(session.capture(), "gEnded") == "gEnded = true";
    };
    // Emitting since the map loaded.
    CHECK_FALSE(ended(0));
    session.issue("Spark", "crew", "spark", 1000);
    session.issue("Quench", "crew", "spark", 5000);
    CHECK_FALSE(ended(4000));
    CHECK(ended(5000));
    CHECK(entity_line(session.capture(), "spark").find(" effect from 1000 to 5000 commands") != std::string::npos);
    session.issue("Spark", "crew", "spark", 8000);
    CHECK_FALSE(ended(8050));
    // It ran for 4 s before the stop.
    CHECK(entity_line(session.capture(), "spark").find(" effect from 4000 commands") != std::string::npos);
    session.issue("Quench", "crew", "spark", 8100);
    CHECK(ended(8100));
    CHECK(with_word(world.trace, "effect #810 'spark'") == std::vector<std::string>{"1.000 effect #810 'spark' starts", "5.000 effect #810 'spark' stops", "8.000 effect #810 'spark' starts",
                                                                                     "8.100 effect #810 'spark' stops"});
    issue_now(session, "Spark", "crew", "crate");
    CHECK(with_word(world.trace, "present GameObject::StartParticleEffect() on #804 'crate'").size() == 1);
    issue_now(session, "AskSpark", "crew", "crate");
    CHECK(with_word(world.trace, "#804 'crate' is no particle effect").size() == 1);
}

TEST_CASE("An object set on a path goes through a person in its way, and an open house's doors are the children its prototype lists under Doors, opened and closed by ID") {
    const Root root("openem4-game-doors");
    prepare_rails(root);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Drift", "crew", "crate", 1000);
    session.run_until(12000);
    CHECK(with_word(world.trace, "#804 'crate' ") == std::vector<std::string>{"1.000 #804 'crate' follows 'Drift'", "11.000 path end #804 'crate' 'Drift': stops"});
    CHECK(position(session, "crate") == game::Vec3{1000, -1000, -782});

    issue_now(session, "Open", "crew", "tent");
    CHECK(global(session.capture(), "gDoor") == "gDoor = int 22");
    CHECK(entity_line(session.capture(), "tent").find(" door 22 open commands") != std::string::npos);
    issue_now(session, "Open", "crew", "tent");
    issue_now(session, "Shut", "crew", "tent");
    issue_now(session, "Shut", "crew", "tent");
    CHECK(with_word(world.trace, "door 22 of") == std::vector<std::string>{"12.000 door 22 of #811 'tent' opens", "12.000 door 22 of #811 'tent' closes"});
    CHECK(entity_line(session.capture(), "tent").find(" door ") == std::string::npos);
    issue_now(session, "Knock", "crew", "tent");
    CHECK(with_word(world.trace, "11 is no door of #811 'tent'").size() == 1);
    issue_now(session, "Third", "crew", "tent");
    CHECK(with_word(world.trace, "door 2 of #811 'tent', which has 2").size() == 1);
}

namespace {
// Written for these tests: a number kept on an object, a vector's length, a null object's ID,
// sounds' numbers, a setting and constants, a trigger, a person's gender and a door animation.
constexpr std::string_view keeping_orders = R"(
int gKUser;
int gKUnset;
float gKLength;
int gKNoID;
int gKSound;
int gKSecondSound;
int gKDetail;
int gKBiological;
int gKSpecial;
bool gKPorch;
bool gKAway;
bool gKBusy;
bool gKFemale;
object Tag : CommandScript { Tag() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); gKUnset = o.GetUserData(); o.SetUserData(7); gKUser = o.GetUserData(); } };
object TagBadly : CommandScript { TagBadly() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.SetUserData(9); Caller->PushActionFly(ACTION_APPEND); } };
object Measure : CommandScript
{
	Measure() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector v(3.f, 4.f, 0.f);
		gKLength = v.GetLen();
		GameObject none;
		gKNoID = none.GetID();
		gKSound = Audio::PlaySample("bell.wav");
		gKSecondSound = Audio::PlaySample("bell.wav");
		Audio::StopSample(gKSound);
		gKDetail = System::GetEnvInt("e4_detaillevel");
		gKBiological = CONTAMINATION_BIOLOGICAL;
		gKSpecial = DAT_SPECIAL;
		gKPorch = Caller->IsCollidingWithTrigger("porch");
		gKBusy = Caller->HasAnyAction();
		Person p(Caller);
		gKFemale = p.GetGender() == GENDER_FEMALE;
	}
};
object AskAway : CommandScript { AskAway() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKAway = Caller->IsCollidingWithTrigger("porch"); } };
object AskNowhere : CommandScript { AskNowhere() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gKAway = Caller->IsCollidingWithTrigger("nowhere"); } };
object OpenUp : CommandScript { OpenUp() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.PlayAnimOpenDoor(DAT_SPECIAL, 1.f); } };
)";

// Written for these tests: ignoring energy and a vehicle's maximum energy.
constexpr std::string_view endurance_orders = R"(
object Endure : CommandScript { Endure() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.PushIgnoreEnergy(); } };
object Relent : CommandScript { Relent() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Target); p.PopIgnoreEnergy(); } };
object Cap : CommandScript { Cap() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.SetMaxEnergy(3500.f); } };
)";
}

TEST_CASE("Scripts keep a number on an object, measure a vector, number the sounds they start, read the detail level, find a person in a trigger and ask a person's gender") {
    const Root root("openem4-game-keeping");
    prepare_rails(root);
    root.write("Game/Command/keeping.script", keeping_orders);
    put(root, "Prototypes/bystander.e4p", fire_file("mod:Prototypes/bystander.e4p", {}, {{"Role", 1}, {"Gender", 1}}, "Skin"));
    content::E4mMap map = rail_yard();
    content::E4mTrigger porch = square("Porch", -1100, 2100, -900, 2300);
    porch.height = 500;
    map.triggers.push_back(porch);
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::World& world = session.world();

    issue_now(session, "Tag", "crew", "crate");
    issue_now(session, "Measure", "crew", 0.f, 0.f);
    issue_now(session, "AskAway", "cougher", 0.f, 0.f);
    issue_now(session, "OpenUp", "crew", "carrier");
    REQUIRE_FALSE(session.failed());
    std::string capture = session.capture();
    // An object no script gave a number answers 0, and a null object's ID is -1. Sounds are
    // numbered from 1. The detail level is the one the probe's machine read.
    for (const char* kept : {"gKUnset = int 0", "gKUser = int 7", "gKLength = float 40a00000", "gKNoID = int -1", "gKSound = int 1", "gKSecondSound = int 2", "gKDetail = int 2",
                             "gKBiological = int 2", "gKSpecial = int 3", "gKPorch = true", "gKAway = false", "gKBusy = false", "gKFemale = true"}) {
        CHECK(global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    CHECK(entity_line(capture, "crate").find(" user data 7") != std::string::npos);
    CHECK(with_word(world.trace, "0.000 present #808 'carrier' Vehicle::PlayAnimOpenDoor(3, 1.000)").size() == 1);

    issue_now(session, "AskNowhere", "crew", 0.f, 0.f);
    CHECK(with_word(world.trace, "no trigger is named 'nowhere'").size() == 1);
    // The number stays with a failed callback.
    issue_now(session, "TagBadly", "crew", "crate");
    CHECK(entity_line(session.capture(), "crate").find(" user data 9") != std::string::npos);
}

namespace {
// Written for these tests: blue and special lights switched and read, as LA Mod's siren and
// floodlight commands and Data's mission 7 do.
constexpr std::string_view light_orders = R"(
bool gLBlue;
bool gLSpecial;
object Flash : CommandScript
{
	Flash() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		v.EnableBlueLights(true);
		v.EnableSpecialLights(true);
		v.EnableSpecialLights(false);
		gLBlue = v.IsBlueLightEnabled();
		gLSpecial = v.IsSpecialLightEnabled();
	}
};
object Signal : CommandScript { Signal() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject o(Target); o.EnableSpecialLights(true); gLSpecial = o.IsSpecialLightEnabled(); } };
object FlashBadly : CommandScript { FlashBadly() { SetValidTargets(ACTOR_VEHICLE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vehicle v(Target); v.EnableBlueLights(false); Caller->PushActionFly(ACTION_APPEND); } };
)";
}

TEST_CASE("Scripts switch an object's blue and special lights and read them back, a failed callback leaves them as it switched them, and the player's key switches each selected vehicle's blue lights") {
    const Root root("openem4-game-lights");
    prepare_rails(root);
    root.write("Game/Command/lights.script", light_orders);
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();

    issue_now(session, "Flash", "crew", "carrier");
    issue_now(session, "Signal", "crew", "crate");
    REQUIRE_FALSE(session.failed());
    std::string capture = session.capture();
    CHECK(global(capture, "gLBlue") == "gLBlue = true");
    CHECK(global(capture, "gLSpecial") == "gLSpecial = true");
    CHECK(entity_line(capture, "carrier").find(" blue lights") != std::string::npos);
    CHECK(entity_line(capture, "carrier").find(" special lights") == std::string::npos);
    CHECK(entity_line(capture, "crate").find(" special lights") != std::string::npos);
    CHECK(entity_line(capture, "waggon").find(" lights") == std::string::npos);
    // A switch is traced when it changes the light, not when it leaves it as it was.
    CHECK(with_word(world.trace, "lights of #808 'carrier'") == std::vector<std::string>{"0.000 blue lights of #808 'carrier' switched on by a script",
                                                                                         "0.000 special lights of #808 'carrier' switched on by a script",
                                                                                         "0.000 special lights of #808 'carrier' switched off by a script"});
    issue_now(session, "FlashBadly", "crew", "carrier");
    CHECK(session.failed());
    CHECK(entity_line(session.capture(), "carrier").find(" lights") == std::string::npos);

    // The key, to the vehicle selected: its lights go on; to a person, refused; to the vehicle
    // again, the lights go off.
    session.select({"carrier"});
    session.toggle_blue_lights("selection", world.now_ms + 50);
    session.toggle_blue_lights("crew", world.now_ms + 50);
    CHECK(session.capture().find("pending 50 blue lights selection\n") != std::string::npos);
    session.run_until(50);
    CHECK(with_word(world.trace, "0.050 blue lights of #808 'carrier' switched on by the player").size() == 1);
    CHECK(with_word(world.trace, "0.050 switch the blue lights of #809 'crew' refused: it is not a vehicle").size() == 1);
    CHECK(entity_line(session.capture(), "carrier").find(" blue lights") != std::string::npos);
    session.toggle_blue_lights("carrier", 100);
    session.run_until(100);
    CHECK(entity_line(session.capture(), "carrier").find(" lights") == std::string::npos);
}

TEST_CASE("A person's ignoring of energy is counted, ending it once more than it began fails, and a vehicle's new maximum energy leaves its energy") {
    const Root root("openem4-game-endurance");
    prepare_fire_objects(root);
    root.write("Game/Command/endurance.script", endurance_orders);
    game::Session session({root.path}, fire_yard({{16, "stoic", "bystander", 50, 60}, {8, "truck", "tanker", 3000}}), "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Endure", "stoic", "stoic", 500);
    session.issue("Cap", "truck", "truck", 1000);
    session.run_until(1000);
    REQUIRE_FALSE(session.failed());
    const auto has = [&](std::string_view line) { return with_word(world.trace, line).size() == 1; };
    CHECK(entity_line(session.capture(), "stoic").find(" ignores energy 1") != std::string::npos);
    CHECK(has("1.000 max energy of #802 'truck' 5000.000 to 3500.000"));
    CHECK(entity_line(session.capture(), "truck").find(" energy 459c4000 max 455ac000") != std::string::npos);
    issue_now(session, "Relent", "stoic", "stoic");
    CHECK(entity_line(session.capture(), "stoic").find(" ignores energy") == std::string::npos);
    issue_now(session, "Relent", "stoic", "stoic");
    CHECK(has("PopIgnoreEnergy on #801 'stoic', which ignores no energy, is not implemented"));
}

namespace {
// Written for these tests: moves to frames, a path's start and speed, an object's speed, an open
// house's entrance and the persons in it, a turn with a third number, a switched animation, and an
// object taken off the ground.
constexpr std::string_view frame_orders = R"(
bool gFBusy;
float gFPathSpeed;
float gFStartX;
int gFEntrance;
int gFTentEntrance;
int gFNonSquadInside;
int gFSquadInside;
int gFListed;
bool gFSwitching;
object Slide : CommandScript { Slide() { SetValidTargets(ACTOR_PERSON | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject frame(Target); Caller->PushActionMoveToPoint(ACTION_NEWLIST, &frame, 2.f); gFBusy = Caller->HasAnyAction(); } };
object Tumble : CommandScript { Tumble() { SetValidTargets(ACTOR_PERSON | ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { GameObject frame(Target); Caller->PushActionMoveToPoint(ACTION_NEWLIST, &frame, 2.f, 3.5f); } };
object Lay : CommandScript
{
	Lay() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Path drift;
		ActorList paths = Game::GetActors(ACTOR_PATH);
		for (int i = 0; i < paths.GetNumActors(); i++)
		{
			Actor *actor = paths.GetActor(i);
			if (actor->HasName("Drift")) drift = Path(actor);
		}
		GameObject o(Target);
		Vector start = drift.GetStartPosition();
		o.SetPosition(start);
		o.SetObjectPath(&drift);
		o.SetSpeed(drift.GetPathSpeed() * 2.f);
		gFPathSpeed = drift.GetPathSpeed();
		gFStartX = start.x;
	}
};
object Rush : CommandScript { Rush() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetSpeed(3.f); } };
object Enter : CommandScript
{
	Enter() { SetValidTargets(ACTOR_OPEN_HOUSE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		OpenHouse h(Target);
		gFEntrance = h.GetEntranceDoorID();
		Person p(Caller);
		p.SetEnteredHouseID(h.GetID());
		gFNonSquadInside = h.NumNonSquadPersonsInside();
		gFSquadInside = h.NumSquadPersonsInside();
		PersonList inside = h.GetNonSquadPersonsInside();
		gFListed = inside.GetNumPersons();
		h.SetDoorCollision(gFEntrance, false);
	}
};
object AskTent : CommandScript { AskTent() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); gFTentEntrance = h.GetEntranceDoorID(); } };
object Fidget : CommandScript { Fidget() { SetValidTargets(ACTOR_PERSON); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionTurnTo(ACTION_NEWLIST, Target, 0.5f); Caller->PushActionSwitchAnim(ACTION_APPEND, "cough"); } };
object AskSwitch : CommandScript { AskSwitch() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { gFSwitching = Caller->IsCurrentAction("EActionSwitchAnim"); } };
object Unground : CommandScript { Unground() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Vector at = Caller->GetPosition(); Caller->SetPosition(Vector(at.x, at.y, -500.f)); Caller->SetPlacementNone(); Caller->UpdatePlacement(); } };
)";

// Hears the speed of each move to a frame that ends, as mission 11 does.
constexpr std::string_view frame_mission = R"(
float gFHeard;
object Frames : MissionScript
{
	Frames() {}
	ActionCallbackResult OnPostAction(const char *Action, ActionCallback *Data)
	{
		if (StrCompare(Action, "EActionMoveToPoint") == 0) gFHeard = Data->Parameters[0].fValue;
		return ACTION_CONTINUE;
	}
};
)";
}

TEST_CASE("An object moves to a frame, its speed going evenly from its own to the one given, and is set on a path from its start at a speed a script gives; an open house's entrance and the persons put in it are found, and an object is taken off the ground") {
    const Root root("openem4-game-frames");
    prepare_rails(root);
    root.write("Game/Command/frames.script", frame_orders);
    root.write("Game/Mission/frames.script", frame_mission);
    const Element closed{"Door", {}, {{"Entrance", 0}}};
    const Element entrance{"Door", {}, {{"Entrance", 1}}};
    const Element doors{"Doors", {{"Child", {closed}, {{"ID", 31}}}, {"Child", {entrance}, {{"ID", 32}}}}, {}};
    put(root, "Prototypes/booth.e4p", element_file("mod:Prototypes/booth.e4p", {"Prototype", {doors}, {}}));
    content::E4mMap map = rail_yard();
    content::E4mObject booth = map.objects.back();
    booth.id = 812;
    booth.name = "booth";
    booth.prototype = "mod:Prototypes/booth.e4p";
    booth.position = {1000, 3000, -782};
    map.objects.push_back(booth);
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/frames.script");
    const game::World& world = session.world();

    // The crate goes the 500 units to the blocker, its speed falling evenly over them from 10 to 2
    // units a tick; the spark is put at Drift's start and follows it at twice its speed of 2, 200 a
    // second, over its 1,000 units.
    session.issue("Slide", "crate", "blocker", 1000);
    session.issue("Tumble", "holder", "blocker", 1000);
    session.issue("Lay", "cougher", "spark", 1000);
    session.issue("Rush", "crew", "crew", 1000);
    session.run_until(3500);
    REQUIRE_FALSE(session.failed());
    CHECK(std::abs(position(session, "crate")[0] - 345.98f) < 0.01f);
    session.run_until(7000);
    CHECK(position(session, "crate") == game::Vec3{500, -1000, -782});
    CHECK(position(session, "spark") == game::Vec3{1000, -1000, -782});
    const auto has = [&](std::string_view line) { return with_word(world.trace, line).size() == 1; };
    CHECK(has("1.050 start #804 'crate' action 1 move to #805 'blocker' at (500.00, -1000.00, -782.00) speed 2.00"));
    CHECK(has("6.000 finish #804 'crate' action 1 move to point"));
    CHECK(has("4.550 finish #806 'holder' action 2 move to point"));
    CHECK(has("1.000 #810 'spark' speed 4.000"));
    CHECK(has("6.000 path end #810 'spark' 'Drift': stops"));
    CHECK(has("1.000 #809 'crew' speed 3.000"));

    issue_now(session, "Enter", "crew", "booth");
    issue_now(session, "AskTent", "crew", "tent");
    issue_now(session, "Fidget", "cougher", "crew");
    issue_now(session, "AskSwitch", "cougher", 0.f, 0.f);
    issue_now(session, "Unground", "crate", 0.f, 0.f);
    REQUIRE_FALSE(session.failed());
    const std::string capture = session.capture();
    for (const char* kept : {"gFBusy = true", "gFPathSpeed = float 40000000", "gFStartX = float 00000000", "gFHeard = float 40000000", "gFEntrance = int 32", "gFTentEntrance = int 0",
                             "gFNonSquadInside = int 1", "gFSquadInside = int 0", "gFListed = int 1", "gFSwitching = false"}) {
        CHECK(global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    CHECK(has("7.000 door 32 of #812 'booth' collision off: no door collides here"));
    CHECK(has("7.000 push #807 'cougher' action 3 turn to #809 'crew' in 0.450 s newlist queue [3]"));
    CHECK(has("7.000 #804 'crate' stays where it is: its placement is none"));
    CHECK(position(session, "crate") == game::Vec3{500, -1000, -500});
    CHECK(entity_line(capture, "crate").find(" unplaced") != std::string::npos);
}

namespace {
// Written for these tests, after the commands and the mission of Data's tutorial: looking into a
// house, going in and out, throwing what one holds and working a switch.
constexpr std::string_view house_orders = R"(
bool gHGround;
bool gHOpen;
bool gHCeiling;
int gHInside;
bool gHFar;
object Scout : CommandScript { Scout() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionScoutHouse(ACTION_NEWLIST, Target); } };
object GoIn : CommandScript
{
	GoIn() { SetValidTargets(ACTOR_OPEN_HOUSE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		OpenHouse h(Target);
		gHGround = h.HasGroundEntrance();
		gHOpen = h.IsOpen();
		Caller->PushActionMove(ACTION_NEWLIST, h.GetEntrancePosition(true));
		Caller->PushActionEnterHouse(ACTION_APPEND, Target);
	}
};
object GoOut : CommandScript { GoOut() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionLeaveHouse(ACTION_NEWLIST, Target); } };
object PeekIn : CommandScript { PeekIn() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); gHCeiling = h.IsCeilingOpen(); gHInside = h.NumSquadPersonsInside(); } };
object CoverUp : CommandScript { CoverUp() { SetValidTargets(ACTOR_OPEN_HOUSE); } void PushActions(GameObject *Caller, Actor *Target, int childID) { OpenHouse h(Target); h.ShowCeiling(true, false, false); } };
object Toss : CommandScript
{
	Toss() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vector at = Game::GetCommandPos();
		Vector from = at;
		Person p(Caller);
		p.SetEquipment(EQUIP_FLASHGRENADE);
		gHFar = p.GetThrowPosition(from);
		if (gHFar) Caller->PushActionMove(ACTION_NEWLIST, from);
		Caller->PushActionThrow(ACTION_APPEND, at);
	}
};
object Press : CommandScript { Press() { SetValidTargets(ACTOR_OBJECT); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionUse(ACTION_NEWLIST, Target); } };
)";
constexpr const char* house_commands[]{"Scout", "GoIn", "GoOut", "PeekIn", "CoverUp", "Toss", "Press"};

// Sets how long working a switch takes as it starts.
constexpr std::string_view house_mission = R"(
object Houses : MissionScript
{
	Houses() {}
	ActionCallbackResult OnPreAction(const char *Action, ActionCallback *Data)
	{
		if (StrCompare(Action, "EActionUse") == 0)
		{
			float *time = reinterpret_cast<float*>(Data->Parameters[2].pValue);
			*time = 1.5f;
		}
		return ACTION_CONTINUE;
	}
};
)";

// A firefighter and a switch, and a hut 800 by 600 units whose entrance is in its east side.
content::E4mMap prepare_houses(const Root& root) {
    prepare_units(root);
    root.write("Game/Command/houses.script", house_orders);
    root.write("Game/Mission/houses.script", house_mission);
    const Element entrance{"Door", {}, {{"Entrance", 1}}};
    const Element doors{"Doors", {{"Child", {entrance}, {{"ID", 41}, {"PosX", 400}, {"PosY", 50}}}}, {}};
    put(root, "Prototypes/hut.e4p", element_file("mod:Prototypes/hut.e4p", {"Prototype", {doors}, {{"ModelName", std::string("mod:Models/hut.v3o")}}}));
    put(root, "Models/hut.v3o", "[VNUM=1.43]\r\n[NUMSURFACES=1]\r\n[NUMVERTICES=3]\r\n[NUMBLENDVERTS=0]\r\n[NUMPOLYGONS=1]\r\n[NUMBONES=0]\r\n"
                                "SRF, wall, 0, 0, 0, wall.dds, 517, 0, 0, 0, , 0, 0, 0, 76, 76, 76, 0, 0\r\n"
                                "D, -40000, -30000, 0, 0, 0, 256, 0, 0, 0, 0, 0, 0\r\n"
                                "D, 40000, 30000, 0, 0, 0, 256, 0, 1024, 0, 0, 0, 0\r\n"
                                "D, 40000, -30000, 25000, 0, 0, 256, 512, 512, 0, 0, 0, 0\r\n"
                                "P, 3, 1, 3, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\r\n"
                                "BOX, -400, -300, 0, 400, 300, 250\r\nN, 0, 0, 0, 3\r\nCBOX, -400.000, -300.000, 0.000, 400.000, 300.000, 250.000\r\n");
    put(root, "Models/Persons/adult_anim.vmo", animation_file({{"BindPose", {1}}, {"ThrowGrenade01", {1000, 1000, 1}}}));
    content::E4mMap map = fire_yard({{16, "crew", "firefighter", 1700, 3050}, {2, "switch", "crate", 2000, 3050}, {8192, "hut", "hut", 1000, 3000}});
    for (content::E4mObject& object : map.objects) object.commands.assign(std::begin(house_commands), std::end(house_commands));
    return map;
}
}

TEST_CASE("A scout looks into a house, whose ceiling comes off as it starts; one goes in through the entrance and is in the house until it leaves, the same from a save") {
    const Root root("openem4-game-house");
    const content::E4mMap map = prepare_houses(root);
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::World& world = session.world();
    const game::Entity hut = session.find_object("hut");
    session.issue("Scout", "crew", "hut", 1000);
    session.run_until(1050);
    CHECK(with_word(world.trace, "ceiling of") == std::vector<std::string>{"1.050 ceiling of #803 'hut' off"});
    check_resume(session, {root.path}, map, "yard", 6100);
    CHECK(with_word(world.trace, "finish #801 'crew'") == std::vector<std::string>{"6.050 finish #801 'crew' action 1 scout"});
    issue_now(session, "PeekIn", "crew", "hut");
    CHECK(global(session.capture(), "gHCeiling") == "gHCeiling = true");
    CHECK(global(session.capture(), "gHInside") == "gHInside = int 0");
    issue_now(session, "CoverUp", "crew", "hut");
    CHECK_FALSE(game::ceiling_open(world, hut));

    issue_now(session, "GoIn", "crew", "hut");
    CHECK(global(session.capture(), "gHGround") == "gHGround = true");
    CHECK(global(session.capture(), "gHOpen") == "gHOpen = false");
    // It walks to 60 units before the entrance and on through it, as far behind it.
    check_resume(session, {root.path}, map, "yard", 12000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "'crew' action 2 move at").front().ends_with("at (1460.00, 3050.00, -782.00)"));
    CHECK(position(session, "crew") == game::Vec3{1340, 3050, -782});
    CHECK(with_word(world.trace, "is in #803 'hut'").size() == 1);
    // A house shows what is in it while squad members are.
    issue_now(session, "PeekIn", "crew", "hut");
    CHECK(global(session.capture(), "gHCeiling") == "gHCeiling = true");
    CHECK(global(session.capture(), "gHInside") == "gHInside = int 1");
    session.issue("GoOut", "crew", "hut", 12500);
    session.run_until(16000);
    CHECK(position(session, "crew") == game::Vec3{1460, 3050, -782});
    CHECK(with_word(world.trace, "is out of #803 'hut'").size() == 1);
    CHECK_FALSE(game::ceiling_open(world, hut));
}

TEST_CASE("One throws what it holds from 500 units away, walking up to there first, and holds nothing after; working a switch takes as long as the mission says when it hears of it") {
    const Root root("openem4-game-throw");
    game::Session session({root.path}, prepare_houses(root), "yard");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/houses.script");
    const game::World& world = session.world();
    issue_now(session, "Toss", "crew", 1700, 4050);
    CHECK(global(session.capture(), "gHFar") == "gHFar = true");
    CHECK(world.registry.get<game::Traits>(session.find_object("crew")).tool == game::Tool::flash_grenade);
    session.run_until(15000);
    CHECK(position(session, "crew") == game::Vec3{1700, 3550, -782});
    CHECK(world.registry.get<game::Traits>(session.find_object("crew")).tool == game::Tool::none);
    issue_now(session, "Toss", "crew", 1700, 4000);
    CHECK(global(session.capture(), "gHFar") == "gHFar = false");
    session.issue("Press", "crew", "switch", 20000);
    session.run_until(23000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, " press") == std::vector<std::string>{"21.550 finish #801 'crew' action 4 press"});
}

TEST_CASE("Trains, held and animated persons, a squad, particle effects and doors give the same trace and captures serially and on any number of workers, at any frame rate") {
    const Root root("openem4-game-rails-workers");
    prepare_rails(root);
    everywhere([&](jobs::Scheduler* jobs, const Drive& drive) {
        game::Session session({root.path}, rail_yard(), "yard", jobs);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/rails.script");
        session.issue("Couple", "train", "waggon", 500);
        session.issue("Couple", "train", "tender", 500);
        session.issue("Ride", "train", 0, 0, 1000);
        session.issue("Hold", "holder", 0, 0, 1000);
        session.issue("Free", "holder", 0, 0, 3000);
        session.issue("Cough", "cougher", 0, 0, 2000);
        session.issue("Board", "crew", "carrier", 1000);
        session.move("carrier", 0, 2000, 1500);
        session.issue("Spark", "cougher", "spark", 1000);
        session.issue("Quench", "cougher", "spark", 4000);
        session.issue("AskSpark", "cougher", "spark", 6000);
        session.issue("Drift", "cougher", "crate", 1000);
        session.issue("Open", "cougher", "tent", 2000);
        std::vector<std::string> record;
        drive.to(session, 8000);
        record.push_back(session.capture());
        drive.to(session, 18000);
        record.push_back(session.capture());
        record.insert(record.end(), session.world().trace.begin(), session.world().trace.end());
        return record;
    });
}


TEST_CASE("Scripts find objects by map ID and name, ask whether they are idle, list persons by name and by kind and vehicles by type, and ask for a free vehicle") {
    const Root root("openem4-game-finding");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    issue_now(session, "Find", "puller", 0, 0);
    REQUIRE_FALSE(session.failed());
    std::string capture = session.capture();
    for (const char* kept : {"gValid = true", "gNamed = true", "gIdle = true", "gActions = int 0", "gFree = true"}) {
        CHECK(orders_global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    // One trapped person, the firefighter and the medic by their unit files, no paramedic; the van
    // of its type, and no boat of the types from VT_FIREFIGHTERS_FMB to VT_FIREFIGHTERS_TFMB.
    CHECK(orders_global(capture, "gCounts").starts_with("gCounts = [int 1, int 1, int 1, int 0, int 1, int 804, int 0, "));
    session.issue("Stroll", "van", 0, 0, 1000);
    session.issue("Find", "puller", 0, 0, 1000);
    session.run_until(1000);
    capture = session.capture();
    CHECK(orders_global(capture, "gIdle") == "gIdle = false");
    CHECK(orders_global(capture, "gActions") == "gActions = int 1");
    CHECK(orders_global(capture, "gFree") == "gFree = false");
}

TEST_CASE("Presentation is traced and changes nothing, the HUD answers that nothing is open, and the tick count is simulated time") {
    const Root root("openem4-game-presentation");
    prepare_salvage(root);
    game::Session session({root.path}, salvage_yard(), "yard");
    session.load_commands();
    const game::World& world = session.world();
    session.run_until(1500);
    const std::string before = session.capture();
    const std::size_t lines = world.trace.size();
    issue_now(session, "Show", "puller", 0, 0);
    REQUIRE_FALSE(session.failed());
    CHECK(lines_from(world, lines + 1) == std::vector<std::string>{
              "1.500 enter Show::PushActions(#803 'puller', floor (0.00, 0.00, -782.00), 0) [load 2]",
              "1.500 present Game::CreateAreaLightsAroundTrigger('yard', 'arealight', 400.000)",
              "1.500 present Game::ShowHelpTextWindow('HELP')",
              "1.500 present Game::ShowHelpTextWindow('HELP', 0)",
              "1.500 present Game::CloseHelpTextWindow()",
              "1.500 present Audio::PlaySoundtrack('1')",
              "1.500 present Audio::SetMusicLevel(0.500)",
              "1.500 present ScriptInterface::BlinkActionButton('EmptyCar')",
              "1.500 present ScriptInterface::BlinkCrewButton('RW', true)",
              "1.500 log '?logged'",
              "1.500 return Show::PushActions",
          });
    const std::string after = session.capture();
    CHECK(orders_global(after, "gRunning") == "gRunning = false");
    CHECK(orders_global(after, "gCount") == "gCount = int 0");
    CHECK(orders_global(after, "gTicks") == "gTicks = int 1500");
    // Apart from the globals the command set, nothing changed.
    CHECK(before.substr(0, before.find("\nload ")) == after.substr(0, after.find("\nload ")));
}

namespace {
// Freeplay parameters written for these tests, in the installed files' layout: the given events,
// the first 5 s in with the boost, the next no sooner than gap seconds after it, and the scores of
// freeplayparameters.xml for a fall and a random fire.
std::string freeplay_parameters(double gap, std::string_view events) {
    return "<freeplayparameters>\n<!-- written for the tests -->\n<MinDurationBetweenEvents value=\"" + std::to_string(gap) +
           "\"/><InitialEventWaitDuration value=\"5.0\"/><InitialEventFrequencyBoost value=\"100000.0\"/><GlobalEventFrequencyFactor value=\"1.0\"/>"
           "<StartBudget value=\"75000\"/>\n<events>" +
           std::string(events) + "</events></freeplayparameters>";
}
constexpr std::string_view fall_event = "<EFPEventFall><Enabled value=\"1\"/><AverageFrequency value=\"6.0\"/></EFPEventFall>";
constexpr std::string_view fire_event = "<EFPRandomFire><Enabled value=\"1\"/><AverageFrequency value=\"6.0\"/></EFPRandomFire>";
constexpr std::string_view other_events = "<EFPEventStroke><Enabled value=\"0\"/><AverageFrequency value=\"6.0\"/></EFPEventStroke>"
                                          "<EFPEventShopLifting><Enabled value=\"1\"/><AverageFrequency value=\"6.0\"/></EFPEventShopLifting>";

void prepare_freeplay(const Root& root, std::string_view parameters) {
    prepare_fire(root);
    put(root, "Specs/fp_params_endless.xml", parameters);
    put(root, "Specs/freeplayparameters.xml", "<freeplayparameters><ScoreFall value=\"250\"/><ScoreRandomFire value=\"1500\"/><ScoreRandomFireNoHouses value=\"500\"/></freeplayparameters>");
}

// The freeplay lines of a trace.
std::vector<std::string> freeplay_lines(const game::World& world) { return with_word(world.trace, " freeplay"); }
}

// Four unnamed bystanders, a named one and four straw bales 2,000 apart, too far for any fire to
// reach another or a person. With 12 events in 10 minutes, at most one a tick, the first 5 s in
// and the others 30 s apart or more, 10 minutes hold at most 20.
TEST_CASE("Freeplay starts its events within the parameters' bounds, on what each may take, the same for one seed at any frame rate and worker count") {
    const Root root("openem4-game-freeplay");
    prepare_freeplay(root, freeplay_parameters(30, std::string(fall_event) + std::string(fire_event) + std::string(other_events)));
    std::vector<OnYard> placed;
    for (int i = 0; i < 4; ++i) placed.push_back({16, "", "bystander", static_cast<float>(i * 400), 3000});
    placed.push_back({16, "watcher", "bystander", 2000, 3000});
    for (int i = 0; i < 4; ++i) placed.push_back({2, "", "straw", static_cast<float>(i * 2000)});
    const content::E4mMap map = fire_yard(placed);
    const auto play = [&](std::uint32_t seed) {
        return everywhere([&](jobs::Scheduler* jobs, const Drive& drive) {
            game::Session session({root.path}, map, "mod:Maps/yard.e4m", jobs);
            session.start_freeplay(seed);
            drive.to(session, 300000);
            std::vector<std::string> lines = freeplay_lines(session.world());
            lines.push_back(session.capture());
            drive.to(session, 600000);
            REQUIRE_FALSE(session.failed());
            const std::vector<std::string> more = freeplay_lines(session.world());
            lines.insert(lines.end(), more.begin() + static_cast<std::ptrdiff_t>(lines.size() - 1), more.end());
            lines.push_back(session.capture());
            return lines;
        });
    };
    const std::vector<std::string> first = play(7);
    CHECK(first[1] == "0.000 freeplay events: seed 7, 2 kinds, 12000 thousandths of an event per 10 minutes, the first from 5000 ms; not generated: EFPEventStroke (disabled), EFPEventShopLifting");
    std::vector<double> starts;
    for (const std::string& line : first) {
        if (line.find(" freeplay: incident ") == std::string::npos || line.find(" at #") == std::string::npos) continue;
        starts.push_back(std::stod(line.substr(0, line.find(' '))));
        const bool fall = line.find(" EFPEventFall at #80") != std::string::npos && line.find("''") != std::string::npos;
        const bool fire = line.find(" EFPRandomFire at #80") != std::string::npos;
        CHECK((fall || fire));
        CHECK(line.find("watcher") == std::string::npos);
    }
    REQUIRE_FALSE(starts.empty());
    CHECK(starts[0] == 5.0);
    CHECK(starts.size() <= 20);
    for (std::size_t i = 1; i < starts.size(); ++i) CHECK(starts[i] - starts[i - 1] >= 30.0);
    // Falls take the unnamed four, then find no place; the bales burn down unattended. The falls
    // run at once: the first casualty would die at 638.8 s.
    std::vector<std::string> events;
    for (const std::string& line : first) {
        if (line.find(" freeplay: ") != std::string::npos && line.find("\n") == std::string::npos) events.push_back(line);
    }
    CHECK(events == std::vector<std::string>{
              "0.000 freeplay: money 75000",
              "5.000 freeplay: incident 1 EFPRandomFire at #808 ''",
              "55.000 freeplay: incident 1 EFPRandomFire failed: #808 '' burnt down",
              "73.800 freeplay: incident 2 EFPRandomFire at #807 ''",
              "123.800 freeplay: incident 2 EFPRandomFire failed: #807 '' burnt down",
              "138.800 freeplay: incident 3 EFPEventFall at #803 ''",
              "175.250 freeplay: incident 4 EFPEventFall at #804 ''",
              "234.550 freeplay: incident 5 EFPEventFall at #801 ''",
              "305.950 freeplay: incident 6 EFPEventFall at #802 ''",
              "397.250 freeplay: incident 7 EFPRandomFire at #809 ''",
              "447.250 freeplay: incident 7 EFPRandomFire failed: #809 '' burnt down",
              "510.200 freeplay: EFPEventFall finds no place",
          });
    // Three incidents run at once at 300 s, four at 600 s, each in the capture.
    const std::string& at_300 = first[first.size() - 6];
    CHECK(at_300.find(
        "\nfreeplay next 264550 incident 6 points 0\n"
        "freeplay kind EFPEventFall started 3 solved 0 failed 0 unplaced 0\n"
        "freeplay kind EFPRandomFire started 2 solved 0 failed 2 unplaced 0\n"
        "incident 3 EFPEventFall from 138800 burning casualties 3\n"
        "incident 4 EFPEventFall from 175250 burning casualties 4\n"
        "incident 5 EFPEventFall from 234550 burning casualties 1\n") != std::string::npos);
    CHECK(first.back().find("\nfreeplay next 540200 incident 8 points 0\n"
                            "freeplay kind EFPEventFall started 4 solved 0 failed 0 unplaced 1\n"
                            "freeplay kind EFPRandomFire started 3 solved 0 failed 3 unplaced 0\n"
                            "incident 3 EFPEventFall from 138800 burning casualties 3\n"
                            "incident 4 EFPEventFall from 175250 burning casualties 4\n"
                            "incident 5 EFPEventFall from 234550 burning casualties 1\n"
                            "incident 6 EFPEventFall from 305950 burning casualties 2\n") != std::string::npos);
    CHECK(play(8) != first);
}

// One unnamed bystander falls at 5 s. Seated in the tanker as a transport and sent home, it is
// carried off as the tanker leaves the map, and the fall scores ScoreFall. Left where it fell, it
// loses 2 life a second and dies at 505 s, and the fall is lost.
TEST_CASE("A freeplay casualty carried off scores its event's points, and one that dies loses the event") {
    const Root root("openem4-game-freeplay-fall");
    prepare_freeplay(root, freeplay_parameters(1000, fall_event));
    content::E4mMap map = fire_yard({{16, "", "bystander", 0, 0}, {8, "tanker", "tanker", 500, 0}});
    map.entries_and_exits = {{true, content::VehicleKind::ground, {3000, 0, -782}, {1, 0, 0}, 0, 500}};
    const auto play = [&](bool carried) {
        game::Session session({root.path}, map, "mod:Maps/yard.e4m");
        session.start_freeplay(1);
        session.run_until(5000);
        if (carried) {
            game::seat(session.world(), session.find_object("#801"), session.find_object("tanker"), true, "the test");
            session.send_home("tanker", 6000);
        }
        session.run_until(600000);
        REQUIRE_FALSE(session.failed());
        std::vector<std::string> lines = freeplay_lines(session.world());
        for (const std::string& line : with_word(session.world().trace, "leave map")) lines.push_back(line);
        lines.push_back(session.capture());
        return lines;
    };
    std::vector<std::string> carried = play(true);
    const std::string carried_capture = carried.back();
    carried.pop_back();
    CHECK(carried == std::vector<std::string>{
              "0.000 freeplay: money 75000",
              "0.000 freeplay events: seed 1, 1 kinds, 6000 thousandths of an event per 10 minutes, the first from 5000 ms; not generated: none",
              "5.000 freeplay: incident 1 EFPEventFall at #801 ''",
              "12.800 freeplay: incident 1: #801 '' carried off",
              "12.800 freeplay: incident 1 EFPEventFall solved: 250 points, 250 in all",
              "12.800 leave map #802 'tanker' at (3000.00, 0.00, -782.00), occupants 1",
          });
    CHECK(carried_capture.ends_with("\nfreeplay next 1005000 incident 2 points 250\nfreeplay kind EFPEventFall started 1 solved 1 failed 0 unplaced 0\n"));
    std::vector<std::string> left = play(false);
    const std::string left_capture = left.back();
    left.pop_back();
    CHECK(std::vector(left.begin() + 2, left.end()) == std::vector<std::string>{
              "5.000 freeplay: incident 1 EFPEventFall at #801 ''",
              "535.050 freeplay: incident 1 EFPEventFall failed: #801 '' died",
          });
    CHECK(left_capture.ends_with("\nfreeplay next 1005000 incident 2 points 0\nfreeplay kind EFPEventFall started 1 solved 0 failed 1 unplaced 0\n"));
}

TEST_CASE("A freeplay casualty screams collapse where it falls") {
    const Root root("openem4-game-freeplay-collapse");
    prepare_freeplay(root, freeplay_parameters(1000, fall_event));
    game::Session session({root.path}, fire_yard({{16, "", "bystander", 0, 0}}), "mod:Maps/yard.e4m");
    session.start_freeplay(1);
    session.run_until(6000);
    REQUIRE_FALSE(session.failed());
    std::vector<std::string> screams;
    for (const game::Presented& call : session.presented()) {
        if (call.call == "scream") screams.push_back(std::to_string(call.ms) + " " + std::get<std::string>(call.arguments.at(0)) + " " + game::label(session.world(), *call.object));
    }
    CHECK(screams == std::vector<std::string>{"5000 collapse #801 ''"});
}

TEST_CASE("Freeplay pays its subsidy at each noon of the day clock, up to the budget's maximum") {
    const Root root("openem4-game-freeplay-subsidy");
    std::string parameters = freeplay_parameters(1000, "");
    parameters.insert(parameters.find("<events>"), "<MaxBudget value=\"120000\"/><Earnings value=\"30000\"/>");
    prepare_freeplay(root, parameters);
    content::E4mMap map = fire_yard({{16, "", "bystander", 0, 0}});
    // At 24 times real time noon comes 2.5 s after 11:59, and again an hour later.
    map.time_of_day = {11, 59, 0};
    game::Session session({root.path}, map, "mod:Maps/yard.e4m");
    session.start_freeplay(1);
    session.run_until(3700000);
    CHECK(with_word(session.world().trace, "money ") == std::vector<std::string>{
              "0.000 freeplay: money 75000",
              "2.500 money 75000 -> 105000: the subsidy at noon",
              "3602.500 money 105000 -> 120000: the subsidy at noon",
          });
}

// Random fires on a straw bale alone, which a firefighter puts out, and on a bale 190 from a
// shed, a house, that catches from it and burns down unattended.
TEST_CASE("A freeplay fire put out scores its event's points, one that spreads takes in what catches from it, and one burnt down loses the event") {
    const Root root("openem4-game-freeplay-fire");
    prepare_freeplay(root, freeplay_parameters(1000, fire_event));
    {
        game::Session session({root.path}, fire_yard({{2, "", "straw", 150}, {16, "crew", "firefighter", 0, 600}}), "mod:Maps/yard.e4m");
        session.load_commands();
        session.start_freeplay(1);
        session.issue("Arm", "crew", 0, 0, 500);
        session.issue("Spray", "crew", "#801", 6000);
        session.run_until(120000);
        REQUIRE_FALSE(session.failed());
        CHECK(with_word(session.world().trace, "#801 '' fire 7") == std::vector<std::string>{
                  "5.000 ignite #801 '' fire 7 (Straw): EFPRandomFire",
                  "14.300 extinguish #801 '' fire 7 (Straw) by water, with 96.64% left to burn",
              });
        // The bale is no house: ScoreRandomFireNoHouses.
        CHECK(with_word(session.world().trace, "14.300 freeplay: incident 1 EFPRandomFire solved: 500 points, 500 in all").size() == 1);
        CHECK(session.capture().find("\nfreeplay next 1005000 incident 2 points 500\nfreeplay kind EFPRandomFire started 1 solved 1 failed 0 unplaced 0\ncommand ") != std::string::npos);
    }
    {
        game::Session session({root.path}, fire_yard({{2, "", "straw", 200}, {4, "", "shed", 450}}), "mod:Maps/yard.e4m");
        session.start_freeplay(3);
        session.run_until(40000);
        CHECK(session.capture().ends_with("\nincident 1 EFPRandomFire from 5000 burning 2 1 casualties houses\n"));
        session.run_until(300000);
        REQUIRE_FALSE(session.failed());
        std::vector<std::string> lines;
        for (const std::string& line : session.world().trace) {
            if (line.find(" freeplay: incident") != std::string::npos || line.find(" ignite ") != std::string::npos || line.find(" burn out ") != std::string::npos) lines.push_back(line);
        }
        // Seed 3 sets the shed burning; the bale catches from it and burns down first.
        CHECK(lines == std::vector<std::string>{
                  "5.000 freeplay: incident 1 EFPRandomFire at #802 ''",
                  "5.000 ignite #802 '' fire 11 (Straw): EFPRandomFire",
                  "5.000 ignite #802 '' fire 12 (Oak): EFPRandomFire",
                  "31.050 ignite #801 '' fire 7 (Straw): heat",
                  "31.050 freeplay: incident 1 spreads to #801 ''",
                  "55.000 burn out #802 '' fire 11 (Straw)",
                  "80.250 burn out #801 '' fire 7 (Straw)",
                  "80.250 freeplay: incident 1 EFPRandomFire failed: #801 '' burnt down",
                  "110.000 burn out #802 '' fire 12 (Oak)",
              });
    }
}

// Four sheds (houses), a bale and ten bystanders for the earthquake, whose averages of 2 houses
// and 5 persons give 1 to 3 houses and 3 to 8 persons; a bystander with a bale 400 from it and
// another 5,000 away for the cigarette, which reaches 10 m, 500 units.
TEST_CASE("An earthquake burns from half to one and a half times its average of houses and injures as many persons, and a cigarette lights only what lies within its reach of a bystander") {
    const Root quake_root("openem4-game-freeplay-quake");
    prepare_freeplay(quake_root, freeplay_parameters(1000, "<EFPEarthquake><Enabled value=\"1\"/><AverageFrequency value=\"1.0\"/>"
                                                           "<AverageNumberOfBurningHouses value=\"2\"/><AverageNumberOfInjuredPersons value=\"5\"/></EFPEarthquake>"));
    std::vector<OnYard> town;
    for (int i = 0; i < 4; ++i) town.push_back({4, "shed" + std::to_string(i), "shed", static_cast<float>(i * 3000), -3000});
    town.push_back({2, "bale", "straw", 0, 0});
    for (int i = 0; i < 10; ++i) town.push_back({16, "", "bystander", static_cast<float>(i * 400), 3000});
    const content::E4mMap quake_map = fire_yard(town);
    std::set<std::size_t> house_counts, person_counts;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        game::Session session({quake_root.path}, quake_map, "mod:Maps/yard.e4m");
        session.start_freeplay(seed);
        session.run_until(5000);
        const std::vector<std::string> started = with_word(session.world().trace, "freeplay: incident 1 EFPEarthquake at ");
        REQUIRE(started.size() == 1);
        const std::string& line = started[0];
        std::size_t houses = 0, persons = 0;
        for (std::size_t at = line.find("'shed"); at != std::string::npos; at = line.find("'shed", at + 1)) ++houses;
        for (std::size_t at = line.find("''"); at != std::string::npos; at = line.find("''", at + 1)) ++persons;
        CHECK(line.find("'bale'") == std::string::npos);
        house_counts.insert(houses);
        person_counts.insert(persons);
        CHECK(with_word(session.world().trace, " injure ").size() == persons);
    }
    CHECK(house_counts == std::set<std::size_t>{1, 2, 3});
    CHECK(*person_counts.begin() >= 3);
    CHECK(*person_counts.rbegin() <= 8);
    CHECK(person_counts.size() > 2);

    const Root cigarette_root("openem4-game-freeplay-cigarette");
    prepare_freeplay(cigarette_root, freeplay_parameters(1000, "<EFPEventCigarette><Enabled value=\"1\"/><AverageFrequency value=\"3.0\"/><MaxDropDistance value=\"10.0\"/></EFPEventCigarette>"));
    const content::E4mMap smoker_map = fire_yard({{16, "", "bystander", 0, 0}, {2, "near", "straw", 400, 0}, {2, "far", "straw", 5000, 0}});
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        game::Session session({cigarette_root.path}, smoker_map, "mod:Maps/yard.e4m");
        session.start_freeplay(seed);
        session.run_until(5000);
        CHECK(with_word(session.world().trace, "freeplay: incident 1 EFPEventCigarette at #802 'near'").size() == 1);
    }
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to its Data directory to run it. Seed 1's
// first 95 s: a random fire at 5 s, another at 54.15 s and an earthquake at 89 s.
TEST_CASE("Data's freeplay starts the events of its endless parameters this world carries, one seed giving one run") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const content::E4mMap map = content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/freeplay.e4m")));
    const auto play = [&](std::uint32_t seed) {
        game::Session session(roots, map, "mod:Maps/freeplay.e4m");
        session.load_commands();
        session.start_freeplay(seed);
        session.run_until(95000);
        REQUIRE_FALSE(session.failed());
        return std::pair(freeplay_lines(session.world()), session.capture());
    };
    const auto [lines, capture] = play(1);
    REQUIRE(lines.size() > 2);
    CHECK(lines[1] == "0.000 freeplay events: seed 1, 9 kinds, 12600 thousandths of an event per 10 minutes, the first from 5000 ms; not generated: EFPEventFlashStrike, "
                      "EFPEventShopLifting, EFPEventCarTheft, EFPEventCarAccident, EFPRabidDog, EFPEventTrafficLightFailure, EFPEventRailwayCrossingFailure, EFPRowdy, "
                      "EFPBomber, EFPHostageTaking, EFPArsonist, EFPDemonstration, EFPBankRobbery, EFPPickpocketing, EFPEventSuicideDrowning, EFPEventSuicideTrack, "
                      "EFPEventSuicideWindow, EFPEventCivilcarDefect, EFPGasExplosion, EFPEventShortCircuit, EFPRunningAmok, EFPBecomingMurderer");
    CHECK(with_word(lines, " at #") == std::vector<std::string>{
              "5.000 freeplay: incident 1 EFPRandomFire at #2858 'Unnamed'",
              "54.150 freeplay: incident 2 EFPRandomFire at #30107 'Unnamed'",
              "89.000 freeplay: incident 3 EFPEarthquake at #4338 'hostages', #2902 'Unnamed', #18887 'Unnamed'; #240771 'Unnamed', #240784 'Unnamed', #237150 'Unnamed', "
              "#240768 'Unnamed', #175938 'Unnamed', #240827 'Unnamed'",
          });
    CHECK(play(1).second == capture);
    CHECK(with_word(play(2).first, " at #") != with_word(lines, " at #"));
}

namespace {
// A person's doctor kind comes from the personnel unit file that lists its prototype.
void make_doctor(const Root& root, std::string_view prototype) {
    const std::filesystem::path file = root.path / "Units/Personnel/Test/010DOCTOR/unit.xml";
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << "<unit id=\"DOCTOR\"><freeplay><missions value=\"22\"><prototypes><prototype name=\"" << prototype
                                          << "\" level=\"0\"/></prototypes><price value=\"25\" /><space value=\"1\" /></missions></freeplay></unit>";
}
}

TEST_CASE("A doctor with nothing to do for 12 seconds treats the injured in reach by itself, nearest first, each to its full life, the same from a save") {
    const Root root("openem4-game-idle-doctor");
    prepare_ward(root);
    make_doctor(root, "mod:Prototypes/doc.e4p");
    content::E4mMap map = ward();
    // A third lies out of reach.
    map.objects[1].life = 1000;
    map.objects[2].life = 1000;
    map.objects.push_back(map.objects[1]);
    map.objects.back().id = 964;
    map.objects.back().position = {0, -1600, -782};
    game::Session session({root.path}, map, "ward");
    session.load_commands();
    const game::World& world = session.world();
    session.run_until(11950);
    CHECK(with_word(world.trace, "by itself").empty());
    // The time it has had nothing to do for is in the save.
    check_resume(session, {root.path}, map, "ward", 16000);
    check_resume(session, {root.path}, map, "ward", 40000);
    CHECK(with_word(world.trace, "by itself") == std::vector<std::string>{
              "12.000 #961 'doc' goes to treat #962 'patient' by itself",
              "19.150 #961 'doc' goes to treat #963 'faint' by itself",
          });
    CHECK(with_word(world.trace, "full life") == std::vector<std::string>{
              "19.150 #962 'patient' has full life; #961 'doc' is done (action 3)",
              "28.500 #963 'faint' has full life; #961 'doc' is done (action 6)",
          });
}

TEST_CASE("A script sets how far a doctor looks for someone to treat by itself") {
    const Root root("openem4-game-doctor-reach");
    prepare_ward(root);
    make_doctor(root, "mod:Prototypes/doc.e4p");
    root.write("Game/Command/reach.script", "object Stay : CommandScript { Stay() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) "
                                            "{ Person p(Caller); p.SetAutoHealDistance(350.f); } };\n");
    content::E4mMap map = ward();
    map.objects[0].commands.push_back("Stay");
    game::Session session({root.path}, map, "ward");
    session.load_commands();
    issue_now(session, "Stay", "doc", 0, 0);
    // The patient lies 300 units off, the other 400.
    check_resume(session, {root.path}, map, "ward", 40000);
    CHECK(with_word(session.world().trace, "by itself") == std::vector<std::string>{"12.000 #961 'doc' goes to treat #962 'patient' by itself"});
}

TEST_CASE("A person on a path stops at a waiting point no one has taken, faces its way for its time and goes on; an animal passes it, and only a gangster stops at a gangster's") {
    const Root root("openem4-game-waiting-point");
    root.write("Game/Command/orders.script", orders);
    for (const auto& [name, role] : {std::pair{"first", 1}, std::pair{"second", 1}, std::pair{"dog", 5}, std::pair{"crook", 3}}) {
        put(root, std::string("Prototypes/") + name + ".e4p", unit_file(std::string("mod:Prototypes/") + name + ".e4p", {{"Role", role}}));
    }
    content::E4mMap map = yard();
    map.objects.clear();
    map.paths.clear();
    std::uint32_t id = 970;
    // Four paths side by side; the second starts 100 behind the others.
    for (const auto& [name, start, y] : {std::tuple{"first", 0.0f, 0.0f}, std::tuple{"second", -100.0f, 60.0f}, std::tuple{"dog", 0.0f, 120.0f}, std::tuple{"crook", 0.0f, 180.0f}}) {
        content::E4mPath path{};
        path.name = std::string(name) + "'s way";
        path.points = {{start, y, -782}, {1500, y, -782}};
        path.lane_offsets = {0};
        path.speed = 2;
        map.paths.push_back(path);
        map.objects.push_back(placed(16, id++, name, {start, y, -782}, path.name));
    }
    const auto point = [&](std::string name, float x, std::uint32_t type) {
        content::E4mWaitingPoint made{};
        made.name = std::move(name);
        made.position = {x, 90, -782};
        made.type = type;
        made.probability = 1;
        made.direction = {0, 1, 0};
        made.size = 150;
        made.active = true;
        made.duration = 5;
        map.waiting_points.push_back(made);
    };
    point("Shop", 500, 0);
    point("Corner", 1000, 5);
    game::Session session({root.path}, map, "walk");
    session.load_commands();
    const game::World& world = session.world();
    session.run_until(1000);
    check_resume(session, {root.path}, map, "walk", 6000);
    session.run_until(30000);
    CHECK(with_word(world.trace, " at waiting point ") == std::vector<std::string>{
              "3.800 stop #970 'first' at waiting point 'Shop'",
              "8.800 stop #973 'crook' at waiting point 'Corner'",
          });
    CHECK(with_word(world.trace, "path end") == std::vector<std::string>{
              "15.000 path end #972 'dog' 'dog's way': stops",
              "16.000 path end #971 'second' 'second's way': stops",
              "20.100 path end #970 'first' 'first's way': stops",
              "20.100 path end #973 'crook' 'crook's way': stops",
          });
}

TEST_CASE("Someone standing in the only way through steps aside if it is idle crew, is passed after a while if not, and stops a vehicle") {
    const Root root("openem4-game-gap");
    prepare_walking(root);
    put(root, "Prototypes/car.e4p", wall_file("mod:Prototypes/car.e4p", 200, 80, 60, 1));
    put(root, "Prototypes/hedge.e4p", wall_file("mod:Prototypes/hedge.e4p", 5000, 100, 200));
    const auto through = [&](float gap, bool crew, std::string_view mover) {
        if (crew) put(root, "Prototypes/guard.e4p", unit_file("mod:Prototypes/guard.e4p", {{"Role", 2}, {"TerrainClass", 10}}));
        // A lane whose only way out is the gap where the guard stands.
        content::E4mMap map = walking_map({
            placed(8, 603, "barrier", {0, 2500 + gap / 2, -782}),
            placed(8, 604, "barrier", {0, -2500 - gap / 2, -782}),
            placed(8, 605, "barrier", {-5000, 0, -782}),
            placed(8, 606, "hedge", {-2500, 300, -782}),
            placed(8, 607, "hedge", {-2500, -300, -782}),
        });
        map.objects[0] = placed(mover == "car" ? 8 : 16, 601, std::string(mover), {-400, 0, -782});
        map.objects[1].position = {0, 0, -782};
        game::Session session({root.path}, map, "gap");
        session.load_commands();
        session.move(mover, 400, 0);
        session.run_until(50);
        const game::Entity one = session.find_object(mover), other = session.find_object("guard");
        double deepest = 0;
        until_done(session, mover, [&](game::Vec3) { deepest = std::max(deepest, game::overlap(session.world(), one, other)); });
        return std::tuple(position(session, mover)[0], deepest, session.world().trace);
    };
    {
        const auto [x, deepest, trace] = through(64, false, "walker");
        CHECK(x == 400);
        CHECK(with_word(trace, " pass #601 'walker' through #602 'guard': there is no way round it").size() == 1);
        CHECK(with_word(trace, " steps aside ").empty());
    }
    {
        const auto [x, deepest, trace] = through(120, false, "car");
        CHECK(x < -100);
        CHECK(deepest == 0);
        CHECK(with_word(trace, " give up #601 'car' action 1: there is no way round #602 'guard'").size() == 1);
    }
    {
        const auto [x, deepest, trace] = through(64, true, "walker");
        CHECK(x == 400);
        CHECK(deepest <= game::person_squeeze + 1);
        CHECK(with_word(trace, " #602 'guard' steps aside for #601 'walker'").size() == 1);
        CHECK(with_word(trace, " pass ").empty());
    }
}

TEST_CASE("Units called together come in one after the other and stop beside each other") {
    const Root root("openem4-game-together");
    prepare_dispatch(root);
    content::E4mMap map = depot();
    // A path gives the map navigation, and so vehicles bodies.
    content::E4mPath road{};
    road.name = "Road";
    road.points = {{3000, 3000, -782}, {4000, 3000, -782}};
    road.lane_offsets = {100};
    road.speed = 8;
    map.paths = {road};
    game::Session session({root.path}, map, "mod:Maps/yard.e4m");
    const game::World& world = session.world();
    for (int i = 0; i < 3; ++i) session.call("CAB", 500, 0, 1000);
    std::vector<game::Entity> cabs;
    while (world.now_ms < 40000) {
        session.run_until(world.now_ms + 50);
        cabs.clear();
        for (const game::Entity entity : world.spawned) {
            if (world.registry.get<game::Identity>(entity).kind == game::Kind::vehicle) cabs.push_back(entity);
        }
        for (std::size_t i = 0; i < cabs.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) REQUIRE(game::overlap(world, cabs[i], cabs[j]) == 0);
        }
    }
    REQUIRE(cabs.size() == 3);
    CHECK(with_word(world.trace, " is in the entry").size() == 2);
    // The places vehicles sent to one point took on the original.
    std::vector<std::string> places;
    for (const game::Entity cab : cabs) places.push_back(game::text(world.registry.get<game::Position>(cab).value));
    CHECK(places == std::vector<std::string>{"(500.00, 0.00, -782.00)", "(650.00, 150.00, -782.00)", "(350.00, 150.00, -782.00)"});
}

TEST_CASE("A person beside a vehicle goes round the end its way leads to, not through it") {
    const Root root("openem4-game-beside");
    prepare_walking(root);
    // 600 long in x and 200 wide, its near side 10 clear of the walker, whose way goes across it.
    put(root, "Prototypes/bus.e4p", wall_file("mod:Prototypes/bus.e4p", 600, 200, 150));
    content::E4mMap map = walking_map({placed(8, 603, "bus", {100, 130, -782})});
    game::Session session({root.path}, map, "beside");
    session.load_commands();
    float farthest = 0;
    session.move("walker", 250, 500);
    session.run_until(50);
    until_done(session, "walker", [&](game::Vec3 at) {
        CHECK_FALSE((at[0] > -200 && at[0] < 400 && at[1] > 30 && at[1] < 230));
        farthest = std::max(farthest, at[0]);
    });
    CHECK(position(session, "walker") == game::Vec3{250, 500, -782});
    CHECK(farthest > 400);
}

namespace {
constexpr std::string_view small_orders = R"(
bool gMoving;
bool gWaiting;
bool gPrefix;
bool gNoPrefix;
bool gNamed;
bool gOnPath;
object Raise : CommandScript
{
	Raise() { SetValidTargets(ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		GameObject sunk(Target);
		sunk.PushActionAppear(ACTION_NEWLIST, 25.f);
	}
};
object Leave : CommandScript
{
	Leave() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		PathList paths("Lane");
		Path *lane = paths.GetPath(0);
		gNamed = StrCompare(lane->GetName(), "Lane") == 0;
		Caller->RemoveObjectPath();
		gOnPath = Caller->HasObjectPath("Lane");
		Person no_one;
		no_one.SetNeverResort(true);
	}
};
object Ask : CommandScript
{
	Ask() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		Vehicle v(Target);
		gWaiting = p.IsWaiting();
		gMoving = v.IsMoving();
		gPrefix = Game::HasNamePrefix("Barrel_01", "barrel");
		gNoPrefix = Game::HasNamePrefix("Bar", "barrel");
	}
};
)";
}

TEST_CASE("An object appears from under the ground at the speed given, a person taken off its path stays, and a person waits and a vehicle moves while they have such an action") {
    const Root root("openem4-game-small");
    root.write("Game/Command/orders.script", std::string(orders) + std::string(small_orders));
    content::E4mMap map = yard();
    for (content::E4mObject& object : map.objects) object.commands = {"Raise", "Leave", "Ask", "Append"};
    map.objects[2].position = {-200, 0, -1032};
    content::E4mPath lane{};
    lane.name = "Lane";
    lane.points = {{0, 0, -782}, {1000, 0, -782}};
    lane.lane_offsets = {0};
    lane.speed = 2;
    map.paths = {lane};
    map.objects[0].path = "Lane";
    game::Session session({root.path}, map, "small");
    session.load_commands();
    session.run_until(1000);
    const game::Vec3 left = position(session, "walker");
    CHECK(left[0] > 0);
    issue_now(session, "Leave", "walker", 0, 0);
    issue_now(session, "Raise", "walker", "crate");
    REQUIRE_FALSE(session.failed());
    session.run_until(6000);
    CHECK(position(session, "walker") == left);
    // 1.25 a tick from its start, the tick after the order: on the ground after 200.
    CHECK(position(session, "crate") == game::Vec3{-200, 0, -907});
    check_resume(session, {root.path}, map, "small", 10950);
    CHECK(position(session, "crate")[2] < -782);
    session.run_until(11050);
    CHECK(position(session, "crate") == game::Vec3{-200, 0, -782});
    CHECK_FALSE(session.world().registry.all_of<game::Actions>(session.find_object("crate")));

    const auto asked = [&] {
        issue_now(session, "Ask", "walker", "van");
        const std::string capture = session.capture();
        return global(capture, "gWaiting") + ", " + global(capture, "gMoving");
    };
    CHECK(asked() == "gWaiting = false, gMoving = false");
    session.move("van", 2000, 500);
    issue_now(session, "Append", "walker", 0, 0);
    session.run_until(12000);
    CHECK(asked() == "gWaiting = true, gMoving = true");
    const std::string capture = session.capture();
    for (const char* kept : {"gPrefix = true", "gNoPrefix = false", "gNamed = true", "gOnPath = false"}) {
        CHECK(global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
}

namespace {
constexpr std::string_view animation_orders = R"(
object Dance : CommandScript { Dance() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetAnimation("dance"); } };
object Stop : CommandScript { Stop() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->SetAnimation("none"); } };
object Switch : CommandScript { Switch() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionSwitchAnim(ACTION_NEWLIST, "cough"); } };
object Step : CommandScript { Step() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionMove(ACTION_NEWLIST, Vector(-1000, 1300, -782), false); } };
object Wound : CommandScript { Wound() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.Injure(INJUREREASON_SHOT); } };
)";
}

TEST_CASE("A person keeps the animation the map, a script or an action gives it until it moves or is injured, also in a save") {
    const Root root("openem4-game-animated");
    prepare_rails(root);
    root.write("Game/Command/animation.script", animation_orders);
    content::E4mMap map = rail_yard();
    map.objects[6].animation = "sitting";
    game::Session session({root.path}, map, "yard");
    session.load_commands();
    const game::Entity cougher = session.find_object("cougher");
    const auto shown = [&] { return std::string(session.animation(cougher, 0).names.front()); };
    CHECK(shown() == "sitting");
    issue_now(session, "Dance", "cougher", 0.f, 0.f);
    CHECK(shown() == "dance");
    issue_now(session, "Stop", "cougher", 0.f, 0.f);
    CHECK(shown() == "idle");

    session.issue("Switch", "cougher", 0, 0, 1000);
    session.run_until(2000);
    CHECK(shown() == "cough");
    CHECK(entity_line(session.capture(), "cougher").find(" plays 'cough'") != std::string::npos);
    check_resume(session, {root.path}, map, "yard", 3000);
    CHECK(shown() == "cough");
    issue_now(session, "Step", "cougher", 0.f, 0.f);
    CHECK(shown() == "cough");
    session.run_until(4000);
    CHECK(shown() == "idle");
    session.run_until(8000);

    issue_now(session, "Dance", "cougher", 0.f, 0.f);
    issue_now(session, "Wound", "cougher", 0.f, 0.f);
    CHECK(shown() == "becomeunconsc2");
}

TEST_CASE("The minimap keeps the picture a script gives it, also in a save") {
    const Root root("openem4-game-minimap");
    prepare_rails(root);
    root.write("Game/Command/minimap.script", R"(object Picture : CommandScript { Picture() { SetValidTargets(ACTOR_FLOOR); } void PushActions(GameObject *Caller, Actor *Target, int childID) { ScriptInterface::SetRadarTexture("mod:Maps/yard_b"); } };)");
    game::Session session({root.path}, rail_yard(), "yard");
    session.load_commands();
    CHECK(session.world().level.minimap.empty());
    issue_now(session, "Picture", "crew", 0.f, 0.f);
    CHECK(session.world().level.minimap == "mod:Maps/yard_b");
    check_resume(session, {root.path}, rail_yard(), "yard", 100);
}

TEST_CASE("What a person does, holds and carries chooses its animation, and its speed how fast it steps") {
    const Root root("openem4-game-animation");
    prepare_stretcher(root);
    game::Session session({root.path}, stretcher_yard(), "yard");
    session.load_commands();
    game::World& world = session.world();
    const auto shown = [&](std::string_view name, float speed = 0) { return session.animation(session.find_object(name), speed); };
    const auto name = [&](std::string_view person, float speed = 0) { return std::string(shown(person, speed).names.front()); };

    issue_now(session, "Carry", "team", "hurt");
    CHECK(name("team", 100) == "walk");
    CHECK(name("hurt") == "becomeunconsc");
    session.run_until(2000);
    CHECK(name("team") == "paramedicget");
    session.run_until(4000);
    CHECK(name("team") == "idleinjured");
    CHECK(name("hurt") == "idleinjured02");
    CHECK(name("team", 100) == "walkinjured");
    CHECK(name("hurt", 100) == "walkinjured02");

    const game::Entity helper = session.find_object("helper");
    CHECK(name("helper") == "idle");
    CHECK(shown("helper", 74).speed == 1);
    CHECK(shown("helper", 148).names.front() == "run");
    CHECK(shown("helper", 165).speed == 1);
    // Feet are not hurried or slowed beyond twice and half.
    CHECK(shown("helper", 1000).speed == 2);
    CHECK(shown("helper", 1).speed == 0.5f);
    CHECK(game::animation_of(world, helper, 1, 100).names.front() == "walkfemale");
    world.registry.get<game::Traits>(helper).tool = game::Tool::extinguisher;
    CHECK(name("helper") == "idleequipped");
    CHECK(name("helper", 200) == "runequipped");
}

TEST_CASE("A person has its tool in the hand, or without one the bag it is given, until it is hurt") {
    const Root root("openem4-game-in-hand");
    prepare_stretcher(root);
    game::Session session({root.path}, stretcher_yard(), "yard");
    game::World& world = session.world();
    const game::Entity helper = session.find_object("helper");
    const auto held = [&] { return std::string(game::animation_of(world, helper, 0, 0, "emcase").hand.equipment); };
    CHECK(session.animation(helper, 0).hand.equipment.empty());
    CHECK(held() == "emcase");
    CHECK(game::animation_of(world, helper, 0, 100, "emcase").names.front() == "walkequipped");
    world.registry.get<game::Traits>(helper).tool = game::Tool::chainsaw;
    CHECK(held() == "chainsaw");
    world.registry.get<game::Traits>(helper).injured = true;
    CHECK(held().empty());
}
