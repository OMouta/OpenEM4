#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/session.hpp"
#include "heap.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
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

TEST_CASE("A command's callbacks run in order and its move reaches the clicked point") {
    const Root root("openem4-game-walk");
    root.write("Game/Command/orders.script", orders);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    REQUIRE(session.loads().size() == 1);
    REQUIRE(session.commands().size() == 8);
    REQUIRE(session.commands()[0].valid_targets == 3);  // ACTOR_FLOOR | ACTOR_OBJECT
    REQUIRE(session.commands()[0].settings == std::vector<std::string>{"SetIcon(walk)", "SetPriority(10)"});

    const std::size_t start = session.world().trace.size();
    session.issue("walk", "Walker", 300, 400);
    session.run_until(6000);
    const std::vector<std::string> expected{
        "0.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (300.00, 400.00, -782.00)",
        "0.000 enter Walk::CheckTarget(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
        "0.000 return Walk::CheckTarget = true",
        "0.000 enter Walk::PushActions(#101 'walker', floor (300.00, 400.00, -782.00), 0) [load 1]",
        "0.000 push #101 'walker' action 1 move to (300.00, 400.00, -782.00) flag true newlist queue [1]",
        "0.000 return Walk::PushActions",
        "0.000 start #101 'walker' action 1 move from (0.00, 0.00, -782.00) to (300.00, 400.00, -782.00)",
        // 500 units at 100 units a second.
        "5.000 finish #101 'walker' action 1 move at (300.00, 400.00, -782.00)",
    };
    REQUIRE(lines_from(session.world(), start) == expected);
    REQUIRE(session.executed().at("void GameObject::PushActionMove(int, Vector, bool)") == 1);
    REQUIRE_FALSE(session.failed());

    SECTION("a command refuses a target its constructor did not name, and an unknown command is reported") {
        const std::size_t before = session.world().trace.size();
        session.issue("Inspect", "walker", 0, 0);
        session.issue("Fly", "walker", 0, 0);
        REQUIRE(lines_from(session.world(), before, false) == std::vector<std::string>{
                    "issue Inspect [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (0.00, 0.00, -782.00), which it does not hold",
                    "refused: the floor is not one of Inspect's valid targets",
                    "issue Fly to #101 'walker': no command of that name is loaded",
                });
        REQUIRE_THROWS_WITH(session.issue("Walk", "nobody", 0, 0), "0 objects are named 'nobody'");
    }
    SECTION("an object that cannot move makes CheckTarget refuse") {
        const std::size_t before = session.world().trace.size();
        session.issue("Walk", "#103", 0, 0);
        REQUIRE(lines_from(session.world(), before, false).back() == "return Walk::CheckTarget = false");
        REQUIRE(queue(session, "crate").empty());
    }
}

// What each insertion mode does to a queue holding a started move and two waits not started.
// None of this is observed in the original yet (inventory section 8, probe 14).
TEST_CASE("Each insertion mode changes a queue with a running move as its name says") {
    const Root root("openem4-game-modes");
    root.write("Game/Command/orders.script", orders);
    struct Case {
        const char* command;
        std::vector<std::string> queue;  // Just after the push.
        std::vector<std::string> effects;  // Trace lines after the push line, without stamps.
    };
    const std::vector<Case> cases{
        {"Newlist", {"*4 wait"}, {"remove #101 'walker' action 1 move: aborted at (50.00, 0.00, -782.00)", "remove #101 'walker' action 2 wait: never started",
                                  "remove #101 'walker' action 3 wait: never started", "return Newlist::PushActions", "start #101 'walker' action 4 wait 5.000 s"}},
        {"Append", {"*1 move", "2 wait", "3 wait", "4 wait"}, {"return Append::PushActions"}},
        {"Insert", {"*4 wait", "1 move", "2 wait", "3 wait"}, {"suspend #101 'walker' action 1 at (50.00, 0.00, -782.00)", "return Insert::PushActions",
                                                              "start #101 'walker' action 4 wait 5.000 s"}},
        {"AfterFirst", {"*1 move", "4 wait", "2 wait", "3 wait"}, {"return AfterFirst::PushActions"}},
        {"ReplaceFirst", {"*4 wait", "2 wait", "3 wait"}, {"remove #101 'walker' action 1 move: aborted at (50.00, 0.00, -782.00)", "return ReplaceFirst::PushActions",
                                                          "start #101 'walker' action 4 wait 5.000 s"}},
    };
    for (const Case& expected : cases) {
        INFO(expected.command);
        game::Session session({root.path}, yard(), "yard");
        session.load_commands();
        session.issue("Errand", "walker", 0, 0);
        session.run_until(500);
        REQUIRE(queue(session, "walker") == std::vector<std::string>{"*1 move", "2 wait", "3 wait"});
        REQUIRE(position(session, "walker") == game::Vec3{50, 0, -782});

        const std::size_t before = session.world().trace.size();
        session.issue(expected.command, "walker", 0, 0);
        REQUIRE(queue(session, "walker") == expected.queue);
        const std::vector<std::string> lines = lines_from(session.world(), before, false);
        REQUIRE(lines[2].starts_with("push #101 'walker' action 4 wait 5.000 s "));
        REQUIRE(std::vector(lines.begin() + 3, lines.end()) == expected.effects);
    }

    SECTION("a suspended move starts again from where it stopped once the inserted action ends") {
        game::Session session({root.path}, yard(), "yard");
        session.load_commands();
        session.issue("Errand", "walker", 0, 0);
        session.run_until(500);
        session.issue("Insert", "walker", 0, 0);
        const std::size_t before = session.world().trace.size();
        session.run_until(5600);
        REQUIRE(lines_from(session.world(), before) == std::vector<std::string>{
                    "5.500 finish #101 'walker' action 4 wait",
                    "5.500 start #101 'walker' action 1 move from (50.00, 0.00, -782.00) to (1000.00, 0.00, -782.00)",
                });
        REQUIRE(position(session, "walker") == game::Vec3{60, 0, -782});
    }
}

TEST_CASE("A move replaced before arrival stops where the unit stands, and the new one starts there") {
    const Root root("openem4-game-replace");
    root.write("Game/Command/orders.script", orders);
    game::Session session({root.path}, yard(), "yard");
    session.load_commands();
    session.issue("Walk", "walker", 1000, 0);
    session.run_until(2000);
    REQUIRE(position(session, "walker") == game::Vec3{200, 0, -782});

    const std::size_t before = session.world().trace.size();
    session.issue("Walk", "walker", 0, 500);
    session.run_until(10000);
    // No callback reports the aborted move: commands have none, and the mission's are not called.
    const std::vector<std::string> expected{
        "2.000 issue Walk [load 1 mod:Scripts/Game/Command/orders.script from root 0] to #101 'walker' at floor (0.00, 500.00, -782.00)",
        "2.000 enter Walk::CheckTarget(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
        "2.000 return Walk::CheckTarget = true",
        "2.000 enter Walk::PushActions(#101 'walker', floor (0.00, 500.00, -782.00), 0) [load 1]",
        "2.000 push #101 'walker' action 2 move to (0.00, 500.00, -782.00) flag true newlist queue [2]",
        "2.000 remove #101 'walker' action 1 move: aborted at (200.00, 0.00, -782.00)",
        "2.000 return Walk::PushActions",
        "2.000 start #101 'walker' action 2 move from (200.00, 0.00, -782.00) to (0.00, 500.00, -782.00)",
        // 538.5 units, reached in the step that ends at 5.4 s after the start.
        "7.400 finish #101 'walker' action 2 move at (0.00, 500.00, -782.00)",
    };
    REQUIRE(lines_from(session.world(), before) == expected);
}

TEST_CASE("Mission timers fire in due order, then start order, and a timer started while others fire waits a step") {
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
		Mission::StartSingleTimer("Same", 1.5f);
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
        "0.000 not called by this world: Story::Update, OnUnitSelected",
        "0.000 enter Story::Start() [load 1]",
        "0.000 timer start 'Once' single 1.500 s due 1.500",
        "0.000 timer start 'Tick' interval 1.000 s due 1.000",
        "0.000 timer start 'Same' single 1.500 s due 1.500",
        "0.000 return Story::Start",
        "1.000 timer fire 'Tick'",
        "1.000 enter Story::OnTimer('Tick', 1.000) [load 1]",
        "1.000 return Story::OnTimer",
        "1.500 timer fire 'Once'",
        "1.500 enter Story::OnTimer('Once', 1.500) [load 1]",
        "1.500 timer start 'Late' single 0.000 s due 1.500",
        "1.500 return Story::OnTimer",
        "1.500 timer fire 'Same'",
        "1.500 enter Story::OnTimer('Same', 1.500) [load 1]",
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
    REQUIRE(lines_from(session.world(), 3) == expected);
    REQUIRE(session.world().timers.empty());
    REQUIRE_FALSE(session.failed());
}

// An invalid script must not leave a gameplay action half done. Here a callback that fails is
// undone as a whole: the actions it pushed before failing are removed and the unit carries on
// with what it was doing. Whether the original keeps them is unknown (probe 11).
TEST_CASE("A callback that fails leaves no action it pushed, and the unit carries on") {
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
    session.issue("Keep", "van", 0, 0);
    game::remove_object(session.world(), session.find_object("van"));
    session.issue("Walk", "walker", 1000, 0);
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
        session.issue(expected.command, "walker", 0, 0);
        const std::vector<std::string> lines = lines_from(session.world(), before, false);
        const auto error = std::ranges::find_if(lines, [](const std::string& line) { return line.starts_with("error "); });
        REQUIRE(error != lines.end());
        CHECK(*error == expected.error);
        CHECK(lines.back() == "rollback 1 changes");
        CHECK(queue(session, "walker") == std::vector<std::string>{"*1 move"});
    }
    REQUIRE(session.failed());
    session.run_until(11000);
    REQUIRE(position(session, "walker") == game::Vec3{1000, 0, -782});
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
    session.issue("Keep", "van", 0, 0);
    game::World& world = session.world();
    const game::Entity van = session.find_object("van");
    game::remove_object(world, van);
    const game::Entity truck = game::spawn(world, {.kind = game::Kind::vehicle, .map_id = 104, .name = "truck"}, {0, 0, -782}, {});
    REQUIRE(entt::to_entity(truck) == entt::to_entity(van));
    REQUIRE(entt::to_version(truck) == entt::to_version(van) + 1);

    const std::size_t before = world.trace.size();
    session.issue("Use", "walker", 0, 0);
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
        session.issue("Errand", "walker", 0, 0);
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
    session.issue("Walk", "walker", 0, 0);
    REQUIRE(lines_from(session.world(), before, false) == std::vector<std::string>{
                "issue Walk [load 2 mod:Scripts/Game/Command/Walk.script from root 0] to #101 'walker' at floor (0.00, 0.00, -782.00)",
                "enter Walk::CheckPossible(#101 'walker') [load 2]",
                "return Walk::CheckPossible = true",
                "enter Walk::PushActions(#101 'walker', floor (0.00, 0.00, -782.00), 0) [load 2]",
                "push #101 'walker' action 1 wait 1.000 s newlist queue [1]",
                "return Walk::PushActions",
                "start #101 'walker' action 1 wait 1.000 s",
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
// The trace from the first order or the mission's constructor on.
std::vector<std::string> scenario_lines(const game::World& world) {
    std::vector<std::string> lines;
    for (const std::string& line : world.trace) {
        if (lines.empty() && line.find(" issue ") == std::string::npos && line.find(" enter Mission01::Mission01()") == std::string::npos) continue;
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
    const std::vector<std::string> movement{
        "1.000 push #1711 'worker01' action 1 move to (-1100.00, 1000.00, -782.00) flag true newlist queue [1]",
        "1.000 start #1711 'worker01' action 1 move from (-1500.99, 1259.85, -782.00) to (-1100.00, 1000.00, -782.00)",
        "3.000 push #1711 'worker01' action 2 move to (-1500.00, 800.00, -782.00) flag true newlist queue [2]",
        "3.000 remove #1711 'worker01' action 1 move: aborted at (-1333.15, 1151.09, -782.00)",
        "3.000 start #1711 'worker01' action 2 move from (-1333.15, 1151.09, -782.00) to (-1500.00, 800.00, -782.00)",
        "6.900 finish #1711 'worker01' action 2 move at (-1500.00, 800.00, -782.00)",
    };

    const std::unique_ptr<game::Session> base = run({data});
    const std::vector<std::string> base_lines = scenario_lines(base->world());
    REQUIRE(base_lines[0].starts_with("1.000 issue MoveTo [load 65 mod:Scripts/Game/Command/move.script from root 0] to #1711 'worker01'"));
    REQUIRE(containing(base_lines, {" enter "}).size() == 4);
    REQUIRE(containing(base_lines, {" enter MoveTo::CheckTarget(", " enter MoveTo::PushActions("}).size() == 4);
    REQUIRE(containing(base_lines, {" push ", " remove ", " start ", " finish "}) == movement);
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
    REQUIRE(containing(la_lines, {" push ", " remove ", " start ", " finish "}) == movement);
    REQUIRE(la->executed().at("bool GameObject::HasCommand(const char*)") == 2);
    REQUIRE_FALSE(base->executed().contains("bool GameObject::HasCommand(const char*)"));
    REQUIRE_FALSE(la->failed());
}

TEST_CASE("Installed mission 01 constructs and its Start stops at the first host function this world lacks") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, mission_01(roots), "mod:Maps/m01.e4m");
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.run_until(5000);
    const std::vector<std::string> lines = scenario_lines(session.world());
    REQUIRE(lines.size() == 7);
    REQUIRE(lines[0] == "0.000 enter Mission01::Mission01() [load 1]");
    REQUIRE(lines[1].starts_with("0.000 not called by this world: Mission01::GetMissionState, "));
    REQUIRE(lines[2] == "0.000 enter Mission01::Start() [load 1]");
    REQUIRE(lines[3] ==
            "0.000 error mod:Scripts/Game/Mission/1.script:222:38: function 'Game::CreateAreaLightsAroundTrigger(char[14], char[10], float)' is not declared or registered");
    REQUIRE(lines[6] == "0.000 rollback 0 changes");
    REQUIRE(session.world().timers.empty());
    REQUIRE(session.failed());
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
    CHECK(count(data_directory, "Command") == std::vector<std::size_t>{103, 107, 104, 100});
    CHECK(count(data_directory, "Mission") == std::vector<std::size_t>{25, 25, 7, 6});
    CHECK(count(mod_directory, "Command") == std::vector<std::size_t>{102, 242, 240, 100});
    CHECK(count(mod_directory, "Mission") == std::vector<std::size_t>{15, 11, 8, 12});
}
