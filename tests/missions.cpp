#include "content/e4m.hpp"
#include "game/session.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {
// A content root in the temporary directory holding files written for these tests.
struct Root {
    std::filesystem::path path;
    explicit Root(std::string_view name) : path(std::filesystem::temp_directory_path() / name) { std::filesystem::remove_all(path); }
    ~Root() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    void put(std::string_view name, std::string_view bytes) const {
        const std::filesystem::path file = path / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
};

std::vector<std::string> with_word(const std::vector<std::string>& lines, std::string_view word) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.find(word) != std::string::npos) kept.push_back(line);
    }
    return kept;
}

// A global of the survey mission as the capture prints it, "gName = value".
std::string global(const std::string& capture, std::string_view name) {
    const std::string scope = capture.substr(capture.find("'mod:Scripts/Game/Mission/survey.script' root"));
    const std::size_t at = scope.find("  " + std::string(name) + " = ");
    REQUIRE(at != std::string::npos);
    return scope.substr(at + 2, scope.find('\n', at) - at - 2);
}

content::E4mObject placed(std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position, std::vector<std::string> commands = {}) {
    content::E4mObject object{};
    object.type = type;
    object.id = id;
    object.name = std::move(name);
    object.prototype = "mod:Prototypes/" + object.name + ".e4p";
    object.position = position;
    object.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    object.commands = std::move(commands);
    return object;
}

// A flat yard at z -782 at half past one: a walker in the pen, a van in the gate, a crate, an open
// house and a pile of objects, two paths.
content::E4mMap survey_yard() {
    content::E4mMap map{};
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    map.time_of_day = {13, 30, 0};
    map.objects = {placed(16, 801, "walker", {0, 0, -782}, {"Walk", "Muddle"}), placed(8, 802, "van", {500, 0, -782}), placed(2, 803, "crate", {-300, 0, -782}),
                   placed(8192, 804, "tent", {1000, 1000, -782})};
    content::E4mTrigger gate{};
    gate.name = "Gate";
    gate.points = {{400, -100, -782}, {600, -100, -782}, {600, 100, -782}, {400, 100, -782}};
    gate.closed = true;
    gate.height = 500;
    map.triggers = {gate};
    content::E4mVirtualObject pen{};
    pen.name = "Pen";
    pen.terrain = "Freely accessible";
    pen.height = 512;
    pen.points = {{-100, -100, -782}, {100, -100, -782}, {100, 100, -782}, {-100, 100, -782}};
    pen.closed = true;
    map.virtual_objects = {pen};
    for (const char* name : {"Walk East", "Walk West"}) {
        content::E4mPath path{};
        path.name = name;
        path.mode = content::PathMode::forward;
        path.points = {{0, -1000, -782}, {name[5] == 'E' ? 300.0f : -300.0f, -1000, -782}};
        path.lane_offsets = {0};
        path.speed = 2;
        path.delete_at_end = false;
        map.paths.push_back(path);
    }
    return map;
}

constexpr std::string_view terrains = R"(<terrains>
<terrain name="Freely accessible"><car value="1.0"/><truck value="1.0"/><traffic value="1.0"/></terrain>
</terrains>
)";

// Written for these tests: a mission whose Start asks the calls the campaign missions make of the
// world and keeps the answers, ends a countdown and fails a timer after changing the level.
constexpr std::string_view survey = R"(
int gPaths, gAreas, gPersons, gInPen, gAtGateCount, gRescued, gRand1, gRand2, gLength, gHouse, gTents, gVans, gHour, gMinute, gLaterMinute, gWalkers;
bool gPathValid, gNullValid, gAreaNamed, gAreaPrefixed, gAtGate, gNoneAtGate, gFormatted, gNamed, gUsable, gWalkEnabled, gSmoking, gEnded, gAssigned;
float gFog, gLife, gHealth, gSeconds;
const char NAME_GATE[] = "gate";
object Survey : MissionScript
{
	Path mPaths[2];
	Person mWalker;
	Survey() {}
	void Keep(const char *prefix, Path *list)
	{
		ActorList paths = Game::GetActors(ACTOR_PATH);
		int count = 0;
		for (int i = 0; i < paths.GetNumActors(); i++)
		{
			Actor *actor = paths.GetActor(i);
			if (actor->HasNamePrefix(prefix))
			{
				list[count] = Path(actor);
				count++;
			}
		}
	}
	void Start()
	{
		ActorList paths = Game::GetActors(ACTOR_PATH);
		gPaths = paths.GetNumActors();
		Keep("walk", mPaths);
		gPathValid = mPaths[1].IsValid();
		Path none;
		gNullValid = none.IsValid();
		ActorList areas(ACTOR_VIRTUAL);
		gAreas = areas.GetNumActors();
		gAreaNamed = areas.GetActor(0)->HasName("PEN");
		gAreaPrefixed = areas.GetActor(0)->HasNamePrefix("pe");

		GameObjectList persons = Game::GetGameObjects(TYPE_PERSON);
		gPersons = persons.GetNumObjects();
		GameObject *first = persons.GetObject(0);
		mWalker = first;
		gAssigned = mWalker.IsValid();
		GameObjectList inPen;
		Game::CollectObstaclesOnVirtualObject("pen", inPen, ACTOR_PERSON);
		gInPen = inPen.GetNumObjects();
		GameObjectList atGate;
		gAtGate = Game::CollectObstaclesOnTrigger(NAME_GATE, atGate, ACTOR_PERSON | ACTOR_VEHICLE);
		gAtGateCount = atGate.GetNumObjects();
		GameObjectList nobody;
		gNoneAtGate = Game::CollectObstaclesOnTrigger(NAME_GATE, nobody, ACTOR_PERSON);

		Mission::SetCounter("rescued", 2);
		Mission::IncCounter("rescued");
		Mission::IncCounter("rescued", 3);
		gRescued = Mission::GetCounter("rescued");
		Mission::SetObjectiveAccomplished("NEVER", true);
		Mission::RemoveObjective("NEVER");
		gRand1 = Math::rand();
		gRand2 = Math::rand();
		char buffer[16];
		gLength = snprintf(buffer, 8, "%d of %d", 30, 700);
		gFormatted = StrCompare(buffer, "30 of 7") == 0;
		Game::GetGameString("OBJ_TENT", buffer, 16);
		gNamed = StrCompare(buffer, "OBJ_TENT") == 0;

		mWalker.SetFlag(OF_USABLE);
		gUsable = mWalker.IsFlagSet(OF_USABLE);
		mWalker.EnableCommand("Walk", false);
		gWalkEnabled = mWalker.IsCommandEnabled("Walk");
		mWalker.SetEnteredHouseID(7);
		gHouse = mWalker.GetEnteredHouseID();
		mWalker.SetCommandable(false);
		mWalker.SetLife(500.f);
		gLife = mWalker.GetLife();
		mWalker.SetHealth(300.f);
		gHealth = mWalker.GetHealth();

		VehicleList vans("van");
		gVans = vans.GetNumVehicles();
		Vehicle van(vans.GetVehicle(0));
		van.SetSmokeLevelDuration(2.f);
		van.SetSmoking(true);
		gSmoking = van.IsSmoking();
		GameObjectList crates = Game::GetGameObjects("crate");
		crates.GetObject(0)->SetPosition(&van);
		OpenHouseList tents("tent");
		gTents = tents.GetNumOpenHouses();

		int h, m, s;
		Game::GetTime(h, m, s);
		gHour = h;
		gMinute = m;
		Game::SetTimeSpeed(60);
		Weather::SetFogIntensity(0.5f);
		gFog = Weather::GetFogIntensity();
		Game::EnableMultiSelection(false);
		System::Error("not %s", "fatal");
		Mission::StartCountDown(1.f);
	}
	void OnCountDownEnded()
	{
		gEnded = true;
		int h, m, s;
		Game::GetTime(h, m, s);
		gLaterMinute = m;
		gSeconds = Game::GetTime();
	}
};
)";

// An order that changes what the mission's calls keep and then fails.
constexpr std::string_view muddle = R"(
object Muddle : CommandScript
{
	Muddle() { SetValidTargets(ACTOR_FLOOR); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Mission::IncCounter("rescued");
		Weather::SetSnowIntensity(1.f);
		Caller->ClearFlag(OF_USABLE);
		Caller->SetCommandable(true);
		Math::rand();
		Mission::StartCountDown(5.f);
		Game::SetTimeSpeed(1);
		GameObjectList vans = Game::GetGameObjects("van");
		Vehicle van(vans.GetObject(0));
		van.SetSmoking(false);
		Mission::AddObjective("TWICE");
		Mission::AddObjective("TWICE");
	}
};
)";
}

TEST_CASE("A mission asks the world what the campaign's missions ask, and a failed callback undoes what it changed") {
    const Root root("openem4-missions-survey");
    root.put("Specs/terrain.xml", terrains);
    root.put("Scripts/Game/Mission/survey.script", survey);
    root.put("Scripts/Game/Command/muddle.script", muddle);
    game::Session session({root.path}, survey_yard(), "survey");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/survey.script");
    session.run_until(1000);
    const game::World& world = session.world();
    std::string capture = session.capture();
    for (const char* kept : {"gPaths = int 2", "gPathValid = true", "gNullValid = false", "gAreas = int 1", "gAreaNamed = true", "gAreaPrefixed = true",
                             "gPersons = int 1", "gAssigned = true", "gInPen = int 1", "gAtGate = true", "gAtGateCount = int 1", "gNoneAtGate = false",
                             "gRescued = int 6", "gRand1 = int 41", "gRand2 = int 18467", "gLength = int 9", "gFormatted = true", "gNamed = true",
                             "gUsable = true", "gWalkEnabled = false", "gHouse = int 7", "gVans = int 1", "gSmoking = true",
                             "gTents = int 1", "gHour = int 13", "gMinute = int 30", "gEnded = true", "gLaterMinute = int 31"}) {
        CHECK(global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    CHECK(global(capture, "gLife") == "gLife = float 43fa0000");
    CHECK(global(capture, "gFog") == "gFog = float 3f000000");
    CHECK(global(capture, "gHealth") == "gHealth = float 43960000");
    CHECK(global(capture, "gSeconds") == "gSeconds = float 3f800000");
    CHECK(capture.find(" in house #7") != std::string::npos);
    CHECK(capture.find(" not commandable") != std::string::npos);
    CHECK(capture.find(" smoking smoke level 40000000") != std::string::npos);
    CHECK(capture.find("counter 'rescued' 6\n") != std::string::npos);
    CHECK(with_word(world.trace, "countdown").size() == 2);
    CHECK(with_word(world.trace, "1.000 countdown ended").size() == 1);
    CHECK(with_word(world.trace, "0.000 objective 'NEVER' was never added").size() == 2);
    CHECK(with_word(world.trace, "0.000 script error 'not fatal'").size() == 1);
    CHECK(with_word(world.trace, "0.000 present Game::EnableMultiSelection(false)").size() == 1);
    CHECK(with_word(world.trace, "0.000 place #803 'crate' at (500.00, 0.00, -782.00)").size() == 1);
    REQUIRE_FALSE(session.failed());

    // The order changes a counter, the weather, a flag, the random numbers, the countdown, the day
    // clock and a vehicle's smoke, then fails: all of it is undone.
    const std::size_t before = world.trace.size();
    session.issue("Muddle", "walker", 0, 0);
    session.run_until(1000);
    CHECK(with_word(std::vector(world.trace.begin() + static_cast<std::ptrdiff_t>(before), world.trace.end()), "rollback") == std::vector<std::string>{"1.000 rollback 6 changes"});
    CHECK(game::compare_captures(capture, session.capture()) == "");
}

// Needs a lawful installation: set OPENEM4_GAME_DATA to the Data directory. Each campaign mission
// runs for 60 s with no orders, after its constructor and Start, as far as it now gets: whether
// Start returns, and the first call that fails and why the world does not answer it. Mission 01
// has its own cases.
TEST_CASE("Installed campaign missions run as far as the world answers their calls") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    struct Expected {
        const char* map;
        const char* script;
        bool starts;
        std::string_view failure;  // Empty for a run of 60 s with no failed call.
    };
    const Expected missions[]{
        {"m02", "2", true, {}},
        {"m03", "3", true, {}},
        {"m04", "4", true, {}},
        // Trains on paths and the gangsters' AI.
        {"m05", "5", false, "0.000 error mod:Scripts/Game/Mission/5.script:159:30: method 'Vehicle::PushActionUsePath(int, char[11], float)' is not registered"},
        {"m06", "6", false, "0.000 error mod:Scripts/Game/Mission/6.script:262:47: method 'Person::SetShootFrequency(float)' is not registered"},
        // A tanker's explosion is no fire child here.
        {"m07", "7", false, "0.000 error mod:Scripts/Game/Mission/7.script:180:49: the fire object is null in 'FireObject::SetActive'"},
        // The installed OnTimer and Start do not parse.
        {"m08", "8", true, "1.000 error mod:Scripts/Game/Mission/8.script:998:29: 'Mission08::OnTimer' does not parse: expected a member name, found '!'"},
        {"m09", "9", false, "0.000 error mod:Scripts/Game/Mission/9.script:317:29: 'Mission09::Start' does not parse: expected ';', found ')'"},
        // Particle effects, rigid bodies and the gangsters' AI.
        {"m10", "10", true, "2.000 error mod:Scripts/Game/Mission/10.script:893:86: method 'GameObject::HasParticleEffectEnded()' is not registered"},
        {"m11", "11", false, "0.000 error mod:Scripts/Game/Mission/11.script:306:40: method 'GameObject::SetCollisionResponseByForces(float)' is not registered"},
        {"m12", "12", true, "1.700 error mod:Scripts/Game/Mission/12.script:564:40: method 'Person::IsResorting()' is not registered"},
        {"m13", "13", true, {}},
        {"m14", "14", false, "0.000 error mod:Scripts/Game/Mission/14.script:221:36: method 'GameObject::SetPhysicsFriction(float)' is not registered"},
        {"m15", "15", false, "0.000 error mod:Scripts/Game/Mission/15.script:156:47: method 'Vehicle::SetCollisionResponseByForces(float)' is not registered"},
        {"m16", "16", true, {}},
        // Objects other than persons and vehicles following paths.
        {"m17", "17", false, "0.000 error mod:Scripts/Game/Mission/17.script:273:23: #7616 'Ice02' cannot follow a path in 'GameObject::SetObjectPath'"},
        {"m18", "18", false, "0.000 error mod:Scripts/Game/Mission/18.script:332:41: method 'Person::SetShootAtPsychologist(bool)' is not registered"},
        {"m19", "19", true, "1.000 error mod:Scripts/Game/Mission/19.script:825:37: method 'Person::PushActionInterruptAnim(int, const char*)' is not registered"},
        {"m20", "20", false, "0.000 error mod:Scripts/Game/Mission/20.script:394:23: method 'GameObject::PushActionNOP(int)' is not registered"},
        // A squad a vehicle carries outside its seats.
        {"tutorial", "tutorial", false, "0.000 error mod:Scripts/Game/Mission/tutorial.script:477:22: method 'Vehicle::AddSquad(Person*)' is not registered"},
        {"d01", "d01", false, "0.000 error mod:Scripts/Game/Mission/d01.script:362:32: EQUIP_DUMMYRIFLE is nothing this world has"},
        {"d02", "d02", true, "60.000 error mod:Scripts/Game/Mission/d02.script:731:122: method 'Person::IsResorting()' is not registered"},
        // An open house's doors.
        {"d03", "d03", true, "0.700 error mod:Scripts/Game/Mission/d03.script:635:39: method 'OpenHouse::GetChildID(int)' is not registered"},
    };
    for (const Expected& mission : missions) {
        DYNAMIC_SECTION("mission " << mission.script) {
            const std::string map = "mod:Maps/" + std::string(mission.map) + ".e4m";
            game::Session session(roots, content::read_e4m(content::read_file(content::find_logical(roots, map))), map);
            session.load_mission("mod:Scripts/Game/Mission/" + std::string(mission.script) + ".script");
            session.run_until(60000);
            const std::vector<std::string>& trace = session.world().trace;
            const auto start = std::ranges::find_if(trace, [](const std::string& line) { return line.find("::Start() [load") != std::string::npos; });
            REQUIRE(start != trace.end());
            const auto returned = std::ranges::find_if(start, trace.end(), [](const std::string& line) { return line.ends_with("::Start"); });
            CHECK((returned != trace.end()) == mission.starts);
            const auto failure = std::ranges::find_if(start, trace.end(), [](const std::string& line) { return line.find(" error ") == line.find(' '); });
            if (mission.failure.empty()) {
                CHECK(failure == trace.end());
                CHECK_FALSE(session.failed());
            } else {
                REQUIRE(failure != trace.end());
                CHECK(failure->starts_with(mission.failure));
            }
            // Mission 16's file holds the name GaperForest, but no object the map reader gives
            // has it, so its own checks complain and it goes on.
            if (std::string_view(mission.script) == "16") CHECK(with_word(trace, "script error 'M16: Gapers in forest not found!'").size() == 1);
        }
    }
}
