#include "content/e4m.hpp"
#include "content/error.hpp"
#include "content/files.hpp"
#include "game/save.hpp"
#include "game/session.hpp"
#include "heap.hpp"
#include "jobs/scheduler.hpp"
#include "resume.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// A content root in the temporary directory holding scripts written for these tests.
struct Root {
    std::filesystem::path path;
    explicit Root(std::string_view name) : path(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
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

// A flat map at z -782 with a person, a vehicle and a crate.
content::E4mMap lot() {
    content::E4mMap map{};
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    const auto place = [&](std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position) {
        content::E4mObject object{};
        object.type = type;
        object.id = id;
        object.name = std::move(name);
        object.prototype = "mod:Prototypes/" + object.name + ".e4p";
        object.position = position;
        map.objects.push_back(std::move(object));
    };
    place(16, 101, "walker", {0, 0, -782});
    place(8, 102, "van", {500, 500, -782});
    place(2, 103, "crate", {-200, 0, -782});
    return map;
}

game::Action wait(std::int64_t ms) { return {.type = game::Action::Type::wait, .remaining_ms = ms}; }

// The walker on its way to (1000, 0) with two waits queued behind the move, the van driving and
// a move ordered for later; run to 1250 ms.
void set_off(game::Session& session) {
    session.move("walker", 1000, 0, 0);
    session.move("van", -500, 500, 0);
    session.move("walker", -300, 0, 6000);
    session.run_until(0);
    game::World& world = session.world();
    game::push(world, session.find_object("walker"), game::Insert::append, wait(1500));
    game::push(world, session.find_object("walker"), game::Insert::append, wait(500));
    session.run_until(1250);
}

// Written for these tests: a mission whose variables hold every kind of value a script has, and
// change at each timer; and a command that counts in a member and a global.
constexpr std::string_view mission = R"(
struct Note
{
	int count;
	float weight;
	char label[16];
};
int gCount = 3;
float gRate;
const char *gName = "start";
char gBuffer[32];
int gTable[4];
int *gPointer;
int *gLost;
Vector gWhere;
Note gNote;
GameObject *gWalker;
object Lot : MissionScript
{
	int mTicks;
	int *mInto;
	GameObject mVan;
	Lot() {}
	void Start()
	{
		int local = 5;
		gLost = &local;
		GameObjectList walkers = Game::GetGameObjects("walker");
		gWalker = walkers.GetObject(0);
		GameObjectList vans = Game::GetGameObjects("van");
		mVan = *vans.GetObject(0);
		gPointer = &gTable[2];
		mInto = &gCount;
		Mission::StartIntervalTimer("tick", 0.5f);
		Mission::StartSingleTimer("late", 3.f);
	}
	void OnTimer(const char *timer, float time)
	{
		static int sFired = 0;
		sFired++;
		mTicks++;
		*gPointer += sFired;
		*mInto += Math::rand() % 7;
		gRate = gRate * 0.5f + time;
		snprintf(gBuffer, 32, "%s %d", timer, sFired);
		gName = timer;
		gNote.count = mTicks;
		gNote.weight += 0.25f;
		gWhere = mVan.GetPosition();
		if (timer == "late")
		{
			gWalker->PushActionMove(ACTION_NEWLIST, Vector(-500, 0, -782), false);
			Mission::StopTimer("tick");
		}
	}
};
)";
constexpr std::string_view command = R"(
int gTallied;
object Tally : CommandScript
{
	int mTimes;
	Tally() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		mTimes++;
		gTallied += mTimes * 10;
		Caller->PushActionWait(ACTION_APPEND, 1.f);
	}
};
)";

// The mission and the command loaded, the command issued at 1 s and 2 s, the units set off as
// set_off does.
void start(const Root& root, game::Session& session) {
    root.write("Game/Mission/lot.script", mission);
    root.write("Game/Command/tally.script", command);
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/lot.script");
    session.issue("Tally", "van", 0, 0, 1000);
    session.issue("Tally", "van", 0, 0, 2000);
    set_off(session);
}

std::string_view text(std::span<const std::byte> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
std::span<const std::byte> bytes(std::string_view text) { return std::as_bytes(std::span(text.data(), text.size())); }

struct Unsaved {
    int value = 0;
};
}

TEST_CASE("A session saved mid-move resumes as if it had not stopped, serial and with workers") {
    const Root root("openem4-save-moves");
    for (const std::size_t workers : {std::size_t{0}, std::size_t{4}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        game::Session session({root.path}, lot(), "lot", &scheduler);
        set_off(session);
        REQUIRE(session.capture().find("  action 3 wait 1500\n") != std::string::npos);
        check_resume(session, {root.path}, lot(), "lot", 4000, &scheduler);
        // Again with what is left: the walker waiting, the later order pending.
        check_resume(session, {root.path}, lot(), "lot", 20000, &scheduler);
        CHECK(session.world().registry.get<game::Position>(session.find_object("walker")).value == game::Vec3{-300, 0, -782});
    }
}

TEST_CASE("A session with scripts saved mid-run resumes as if it had not stopped, serial and with workers") {
    const Root root("openem4-save-scripts");
    for (const std::size_t workers : {std::size_t{0}, std::size_t{4}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        game::Session session({root.path}, lot(), "lot", &scheduler);
        start(root, session);
        // Before the second command and the single timer, after both, and once all is done.
        check_resume(session, {root.path}, lot(), "lot", 2500, &scheduler);
        check_resume(session, {root.path}, lot(), "lot", 4000, &scheduler);
        check_resume(session, {root.path}, lot(), "lot", 20000, &scheduler);
    }
}

TEST_CASE("A save refuses while a script runs") {
    const Root root("openem4-save-running");
    game::Session session({root.path}, lot(), "lot");
    std::string refusal;
    session.on_host_call([&](std::string_view signature, const script::HostCall&) {
        if (signature != "void Mission::StopTimer(const char*)") return;
        try {
            session.save();
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
    });
    start(root, session);
    session.run_until(3000);
    CHECK(refusal == "the session cannot be saved now: a script is running, and a save holds no script's call stack");
}

// Scripts hold objects by identifier, which the capture does not show.
TEST_CASE("A resumed world gives new objects the identifiers the uninterrupted one gives") {
    const Root root("openem4-save-identifiers");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    game::remove_object(session.world(), session.find_object("crate"));
    game::remove_object(session.world(), session.find_object("van"));
    const std::string save = session.save();
    const std::unique_ptr<game::Session> resumed = game::Session::resume({root.path}, lot(), "lot", save, "identifiers");
    for (game::Session* run : {&session, resumed.get()}) {
        std::vector<game::Entity> made;
        for (int i = 0; i < 3; ++i) made.push_back(game::spawn(run->world(), {.kind = game::Kind::object, .name = "box"}, {0, 0, -782}, {}));
        CHECK(made == std::vector{game::Entity{0x1'00000002}, game::Entity{0x1'00000003}, game::Entity{4}});
    }
    CHECK(resumed->capture() == session.capture());
}

TEST_CASE("A save names the map it was made on, its version and its digest") {
    const Root root("openem4-save-header");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    const std::string save = session.save();
    CHECK(game::Session::saved_map(save, "a") == "lot");
    CHECK_THROWS_WITH(game::Session::resume({root.path}, lot(), "other", save, "a"), "save a was made on lot, not other");
    CHECK_THROWS_WITH(game::Session::check_save("OPENEM4", "a"), "save a: not an OpenEM4 save");
    std::string later = save;
    later[8] = 3;
    CHECK_THROWS_WITH(game::Session::check_save(later, "a"), "save a: version 3, which this build does not read; it reads version 2");
    std::string damaged = save;
    damaged[damaged.size() / 2] ^= 1;
    CHECK_THROWS_WITH(game::Session::check_save(damaged, "a"), "save a: its bytes do not match its digest: it is damaged");
    std::string longer = save + "x";
    CHECK_THROWS_AS(game::Session::check_save(longer, "a"), content::Error);
}

TEST_CASE("A save is written through a new file, so that a write that fails or stops part way leaves the save that was there") {
    const Root root("openem4-save-files");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    const std::string first = session.save();
    session.run_until(2000);
    const std::string second = session.save();
    REQUIRE(first != second);
    const std::filesystem::path saves = root.path / "user" / "saves";
    const std::filesystem::path file = saves / "slot", temporary = saves / "slot.new";
    game::write_save(file, first);
    CHECK(game::read_save(file) == first);
    CHECK_FALSE(std::filesystem::exists(temporary));

    // A write stopped before the new file took the old one's place, as by a crash, leaves half a
    // new file and the old save as it was; the next write goes ahead.
    std::ofstream(temporary, std::ios::binary).write(second.data(), static_cast<std::streamsize>(second.size() / 2));
    CHECK(game::read_save(file) == first);
    game::write_save(file, second);
    CHECK(game::read_save(file) == second);
    CHECK_FALSE(std::filesystem::exists(temporary));

    // A write that fails leaves the old save: here the new file cannot be made, as a folder has its
    // name.
    std::filesystem::create_directory(temporary);
    std::filesystem::create_directory(temporary / "taken");
    CHECK_THROWS_AS(game::write_save(file, first), content::Error);
    CHECK(game::read_save(file) == second);
    std::filesystem::remove_all(temporary);

    // A damaged save never replaces a good one, and a damaged file is diagnosed when read.
    std::string damaged = first;
    damaged[damaged.size() / 2] ^= 1;
    const std::string named = file.string();
    CHECK_THROWS_WITH(game::write_save(file, damaged), "save " + named + ": its bytes do not match its digest: it is damaged");
    CHECK(game::read_save(file) == second);
    std::ofstream(file, std::ios::binary | std::ios::trunc).write(damaged.data(), static_cast<std::streamsize>(damaged.size()));
    CHECK_THROWS_WITH(game::read_save(file), "save " + named + ": its bytes do not match its digest: it is damaged");
    CHECK_THROWS_AS(game::read_save(saves / "missing"), content::Error);
}

TEST_CASE("A save refuses while a callback's changes are recorded and for a component it does not hold") {
    const Root root("openem4-save-refusals");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    game::World& world = session.world();
    world.journal.emplace();
    CHECK_THROWS_WITH(session.save(), "the session cannot be saved now: a callback's changes are being recorded");
    world.journal.reset();
    // A component added to the world must be saved: one that is not makes saving refuse, so that a
    // test catches it.
    world.registry.emplace<Unsaved>(session.find_object("crate"));
    CHECK_THROWS_WITH(session.save(), Catch::Matchers::StartsWith("the session cannot be saved now: a component a save does not hold, "));
    world.registry.remove<Unsaved>(session.find_object("crate"));
    CHECK_NOTHROW(session.save());
}

TEST_CASE("Reading a save fails cleanly on every truncation and changed byte") {
    const Root root("openem4-save-sweep");
    game::Session session({root.path}, lot(), "lot");
    start(root, session);
    const std::string save = session.save();
    const auto check = [](std::span<const std::byte> data) { game::Session::check_save(text(data), "swept"); };
    // Reading makes a session's state, most of what a read holds.
    const std::size_t valid = peak_heap([&] { check(bytes(save)); });
    // The header is checked first, and the digest catches a changed byte in the rest.
    CHECK(sweep(bytes(save), valid + heap_for(bytes(save), 4), check) == "");
    // Signed again after each change, so the reader's own checks see every change. A changed byte
    // can give an entity a kind of component no other has, whose storage takes a page of 4096
    // identifiers and one of 1024 components, the cabin the largest.
    const std::size_t page = 4096 * sizeof(game::Entity) + 1024 * sizeof(game::Cabin);
    const std::string payload = save.substr(28);
    CHECK(sweep(bytes(payload), valid + page + heap_for(bytes(save), 8), [](std::span<const std::byte> data) { game::Session::check_save(game::seal(text(data)), "swept"); }) == "");
}


namespace {
// Runs session to each of times in turn and saves there, then runs it to end_ms. Each save,
// resumed and run to end_ms, must reach the same capture, outcome and score, with the trace the
// uninterrupted run gave from the save on.
void check_saves(game::Session& session, const std::vector<std::filesystem::path>& roots, const content::E4mMap& map, std::string_view map_name,
                 const std::vector<std::int64_t>& times, std::int64_t end_ms, jobs::Scheduler* jobs) {
    std::vector<std::pair<std::string, std::size_t>> saves;
    for (const std::int64_t ms : times) {
        session.run_until(ms);
        saves.emplace_back(session.save(), session.world().trace.size());
    }
    session.run_until(end_ms);
    const std::string capture = session.capture();
    const std::vector<std::string>& trace = session.world().trace;
    for (std::size_t i = 0; i < times.size(); ++i) {
        INFO("saved at " << times[i] << " ms");
        const std::unique_ptr<game::Session> resumed = game::Session::resume(roots, map, map_name, saves[i].first, "installed", jobs);
        resumed->run_until(end_ms);
        CHECK(resumed->world().trace == std::vector<std::string>(trace.begin() + static_cast<std::ptrdiff_t>(saves[i].second), trace.end()));
        CHECK(first_difference(capture, resumed->capture()) == "");
        CHECK(resumed->outcome() == session.outcome());
        CHECK(resumed->score() == session.score());
    }
}

content::E4mMap installed_map(const std::vector<std::filesystem::path>& roots, std::string_view logical) {
    return content::read_e4m(content::read_file(content::find_logical(roots, logical)));
}
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to the Data directory to run it. Mission 01's
// orders are the T09 command line's: saved as the units arrive, during a treatment, as the
// cutscene's camera moves, as its Collapse timer is due, while the debris falls, and while the
// RTWs drive home with the injured on board.
TEST_CASE("Installed mission 01's success run resumes from saves mid-action to the same end and score") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const content::E4mMap map = installed_map(roots, "mod:Maps/m01.e4m");
    jobs::Scheduler scheduler(0);
    game::Session session(roots, map, "mod:Maps/m01.e4m", &scheduler);
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.call("RW", -780, 1080, 0);
    session.call("RTW", -560, 1260, 0);
    session.call("RTW", -720, 1040, 0);
    for (const char* vehicle : {"#96308", "#96310", "#96313"}) session.issue("EmptyCar", vehicle, vehicle, 38000);
    session.issue("Pull", "#96309", "Plank", 40000);
    session.issue("Heal", "#96311", "Injured2", 40000);
    session.issue("Heal", "#96314", "Injured", 51000);
    session.issue("Lift", "#96312", "Injured2", 67000);
    session.issue("Lift", "#96315", "Injured", 80000);
    session.issue("EnterCar", "#96312", "#96310", 100000);
    session.issue("EnterCar", "#96315", "#96313", 105000);
    session.issue("EnterCar", "#96311", "#96310", 115000);
    session.issue("EnterCar", "#96314", "#96313", 120000);
    session.issue("GoHome", "#96310", "#96310", 130000);
    session.issue("GoHome", "#96313", "#96313", 135000);
    check_saves(session, roots, map, "mod:Maps/m01.e4m", {37000, 55000, 70500, 71200, 71400, 140000}, 300000, &scheduler);
    CHECK(session.outcome() == game::Outcome::succeeded);
    CHECK(session.world().now_ms == 152200);
}

// Needs a lawful installation, as above. Freeplay's seed 1 sets two houses burning by 54 s and an
// earthquake at 89 s; saved while both fires spread and as the earthquake's persons flee, with
// workers finding routes.
TEST_CASE("Installed seeded freeplay resumes from saves mid-incident as if it had not stopped") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    const content::E4mMap map = installed_map(roots, "mod:Maps/freeplay.e4m");
    jobs::Scheduler scheduler(4);
    game::Session session(roots, map, "mod:Maps/freeplay.e4m", &scheduler);
    session.load_commands();
    session.start_freeplay(1);
    check_saves(session, roots, map, "mod:Maps/freeplay.e4m", {64000, 89500}, 110000, &scheduler);
    CHECK(session.freeplay_events()->incidents.size() == 3);
}
