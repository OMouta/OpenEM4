#include "content/e4m.hpp"
#include "game/rigid.hpp"
#include "game/session.hpp"
#include "jobs/scheduler.hpp"
#include "resume.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <tuple>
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

// A prototype file whose physics object holds one box, width along x, height along y and length
// along z, standing on the object's origin, of a mass with a friction and a bounce as the
// installed geoms give them; or with no physics object when width is 0.
std::string box_file(std::string_view logical, float width, float height, float length, float mass, float bounce = 0.2f) {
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
    const auto real = [&](std::string_view name, float value) {
        text(name);
        u32(2);
        u32(std::bit_cast<std::uint32_t>(value));
    };
    text(logical);
    u32(1);
    if (width == 0) {
        open("Prototype", 0);
        u32(0);
        return out;
    }
    open("Prototype", 1);
    open("PhysicsObject", 1);
    open("RigidBody", 1);
    open("Geom", 0);
    u32(13);
    text("class");
    u32(1);
    u32(1);
    for (const char* name : {"x", "y", "z", "Yaw", "Pitch", "Roll"}) real(name, 0);
    real("width", width);
    real("height", height);
    real("length", length);
    real("mass", mass);
    real("friction", 30);
    real("bounce", bounce);
    u32(12);
    for (const char* name : {"x", "y", "z"}) real(name, 0);
    for (int i = 0; i < 9; ++i) real("R" + std::to_string(i), i % 4 == 0 ? 1.0f : 0.0f);
    u32(3);
    real("modelTransX", 0);
    real("modelTransY", 0);
    real("modelTransZ", length / 2);
    u32(0);
    return out;
}

content::E4mObject placed(std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position) {
    content::E4mObject object{};
    object.type = type;
    object.id = id;
    object.name = std::move(name);
    object.prototype = "mod:Prototypes/" + object.name + ".e4p";
    object.position = position;
    object.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    return object;
}

// Mission 01's flat ground at z -782, with an area so that the map has navigation and its objects
// bodies: a beam 500 units above a crate, a second beam that nobody unfreezes, a box on the
// ground, a sign without a physics shape and a walker.
content::E4mMap site() {
    content::E4mMap map;
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    map.objects = {placed(2, 201, "beam", {0, 0, -282}), placed(2, 202, "crate", {0, 0, -782}), placed(2, 203, "spare", {300, 0, -282}),
                   placed(2, 204, "box", {600, 0, -782}),  placed(2, 205, "sign", {-600, 0, -782}), placed(16, 206, "walker", {-1000, 0, -782})};
    content::E4mVirtualObject area{};
    area.name = "Near";
    area.terrain = "Freely accessible";
    area.height = 512;
    area.points = {{900, 900, -782}, {1000, 900, -782}, {1000, 1000, -782}, {900, 1000, -782}};
    area.closed = true;
    map.virtual_objects = {area};
    return map;
}

// The site's prototypes, the beam and the crate without bounce, and a mission whose timers drop
// the beam and push the box at 1 s, and at 2 s set the spare falling and push it, then fail on
// the walker.
void prepare(const Root& root, std::string_view mission) {
    root.put("Prototypes/beam.e4p", box_file("mod:Prototypes/beam.e4p", 40, 40, 40, 10, 0));
    root.put("Prototypes/spare.e4p", box_file("mod:Prototypes/spare.e4p", 40, 40, 40, 10));
    root.put("Prototypes/crate.e4p", box_file("mod:Prototypes/crate.e4p", 200, 200, 100, 50, 0));
    root.put("Prototypes/box.e4p", box_file("mod:Prototypes/box.e4p", 100, 100, 100, 10));
    root.put("Prototypes/sign.e4p", box_file("mod:Prototypes/sign.e4p", 0, 0, 0, 0));
    root.put("Prototypes/walker.e4p", box_file("mod:Prototypes/walker.e4p", 0, 0, 0, 0));
    root.put("Scripts/Game/Mission/site.script", mission);
}

constexpr std::string_view collapse = R"(
object Site : MissionScript
{
	GameObject mBeam;
	GameObject mBox;
	GameObject mSpare;
	GameObject mWalker;
	Site() {}
	void Start()
	{
		GameObjectList beams = Game::GetGameObjects("beam");
		mBeam = *beams.GetObject(0);
		GameObjectList boxes = Game::GetGameObjects("box");
		mBox = *boxes.GetObject(0);
		GameObjectList spares = Game::GetGameObjects("spare");
		mSpare = *spares.GetObject(0);
		GameObjectList walkers = Game::GetGameObjects("walker");
		mWalker = *walkers.GetObject(0);
		Mission::StartSingleTimer("drop", 1.f);
		Mission::StartSingleTimer("fail", 2.f);
	}
	void OnTimer(const char *timer, float time)
	{
		if (timer == "drop")
		{
			mBeam.UnfreezePhysics();
			Vector at = mBox.GetPosition();
			at.z += 50.f;
			mBox.ApplyForce(0, at, Vector(2000.f, 0, 0));
		}
		if (timer == "fail")
		{
			mSpare.UnfreezePhysics();
			mSpare.ApplyForce(0, mSpare.GetPosition(), Vector(0, 400.f, 0));
			mWalker.UnfreezePhysics();
		}
	}
	void OnCollision(GameObject *a, GameObject *b) {}
};
)";

// The site with one of its objects placed elsewhere.
content::E4mMap moved(std::string_view name, std::array<float, 3> position) {
    content::E4mMap map = site();
    for (content::E4mObject& object : map.objects) {
        if (object.name == name) object.position = position;
    }
    return map;
}

// A mission whose timers give bodies settings at 0.5 s (set), drop the beam and the spare and push
// the box at 1 s as collapse does, and at 2 s give more (again) and fail on the walker.
std::string with_settings(std::string_view set, std::string_view again = {}) {
    return std::string(R"(
object Site : MissionScript
{
	GameObject mBeam;
	GameObject mCrate;
	GameObject mBox;
	GameObject mSpare;
	GameObject mWalker;
	Site() {}
	void Start()
	{
		GameObjectList beams = Game::GetGameObjects("beam");
		mBeam = *beams.GetObject(0);
		GameObjectList crates = Game::GetGameObjects("crate");
		mCrate = *crates.GetObject(0);
		GameObjectList boxes = Game::GetGameObjects("box");
		mBox = *boxes.GetObject(0);
		GameObjectList spares = Game::GetGameObjects("spare");
		mSpare = *spares.GetObject(0);
		GameObjectList walkers = Game::GetGameObjects("walker");
		mWalker = *walkers.GetObject(0);
		Mission::StartSingleTimer("set", 0.5f);
		Mission::StartSingleTimer("drop", 1.f);
		Mission::StartSingleTimer("fail", 2.f);
	}
	void OnTimer(const char *timer, float time)
	{
		if (timer == "set")
		{
)") + std::string(set) + R"(
		}
		if (timer == "drop")
		{
			mBeam.UnfreezePhysics();
			mSpare.UnfreezePhysics();
			Vector at = mBox.GetPosition();
			at.z += 50.f;
			mBox.ApplyForce(0, at, Vector(2000.f, 0, 0));
		}
		if (timer == "fail")
		{
)" + std::string(again) + R"(
			mWalker.UnfreezePhysics();
		}
	}
	void OnCollision(GameObject *a, GameObject *b) {}
};
)";
}

std::vector<std::string> with_word(const std::vector<std::string>& lines, std::string_view word) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.find(word) != std::string::npos) kept.push_back(line);
    }
    return kept;
}

game::Vec3 position(game::Session& session, std::string_view name) { return session.world().registry.get<game::Position>(session.find_object(name)).value; }
}

TEST_CASE("An unfrozen object falls from the next step, lands on what lies below and rests there; one never unfrozen stays") {
    const Root root("openem4-rigid-fall");
    prepare(root, collapse);
    game::Session session({root.path}, site(), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    const game::World& world = session.world();
    session.run_until(1000);
    CHECK(with_word(world.trace, "unfreeze #201 'beam'") == std::vector<std::string>{"1.000 unfreeze #201 'beam'"});
    // Set falling in the callback, it is still where the map put it.
    CHECK(position(session, "beam") == game::Vec3{0, 0, -282});
    CHECK(session.capture().find("  falling turned 00000000 00000000 00000000 3f800000\n") != std::string::npos);
    session.run_until(1050);
    const game::Vec3 first = position(session, "beam");
    CHECK(first[2] < -282);
    // 400 units, 6.25 m, take 1.13 s to fall under Earth's gravity.
    session.run_until(2000);
    CHECK(position(session, "beam")[2] > -682);
    CHECK(position(session, "beam")[2] < first[2]);
    session.run_until(8000);
    const std::vector<std::string> rest = with_word(world.trace, "rest #201 'beam'");
    REQUIRE(rest.size() == 1);
    // On the crate's top, 100 units up, within Jolt's slop of 2 cm.
    const game::Vec3 landed = position(session, "beam");
    CHECK(std::abs(landed[0]) < 1);
    CHECK(std::abs(landed[1]) < 1);
    CHECK(landed[2] > -684);
    CHECK(landed[2] < -680);
    const std::string capture = session.capture();
    CHECK(capture.find(" resting\n") != std::string::npos);
    // At rest it stays.
    session.run_until(10000);
    CHECK(position(session, "beam") == landed);
    CHECK(position(session, "crate") == game::Vec3{0, 0, -782});
    CHECK_FALSE(world.registry.all_of<game::Falling>(session.find_object("crate")));
}

TEST_CASE("OnCollision hears of two objects meeting once each way round, the falling one first, and of what touches the ground with null") {
    const Root root("openem4-rigid-collision");
    prepare(root, collapse);
    game::Session session({root.path}, site(), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    session.run_until(8000);
    const game::World& world = session.world();
    const std::vector<std::string> told = with_word(world.trace, " enter Site::OnCollision(");
    const std::vector<std::string> told_of_crate = with_word(told, "#202 'crate'");
    REQUIRE(told_of_crate.size() == 2);
    CHECK(told_of_crate[0].ends_with(" enter Site::OnCollision(#201 'beam', #202 'crate') [load 1]"));
    CHECK(told_of_crate[1].ends_with(" enter Site::OnCollision(#202 'crate', #201 'beam') [load 1]"));
    // About 1.13 s after it began to fall.
    CHECK(told_of_crate[0].starts_with("2.250 "));
    CHECK(told_of_crate[1].starts_with("2.250 "));
    CHECK(with_word(world.trace, " touch ") == std::vector<std::string>{"2.250 touch #201 'beam' and #202 'crate'"});
    // The box slides over the ground, and the spare falls on it.
    CHECK_FALSE(with_word(told, "(#204 'box', null)").empty());
    CHECK_FALSE(with_word(told, "(#203 'spare', null)").empty());
}

TEST_CASE("ApplyForce sets an object falling and pushes it along the force; a failed callback keeps both") {
    const Root root("openem4-rigid-force");
    prepare(root, collapse);
    game::Session session({root.path}, site(), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    const game::World& world = session.world();
    session.run_until(1000);
    CHECK(with_word(world.trace, "#204 'box'") == std::vector<std::string>{
              "1.000 unfreeze #204 'box'",
              "1.000 force (2000.00, 0.00, 0.00) on #204 'box' at (600.00, 0.00, -732.00)",
          });
    CHECK(position(session, "box") == game::Vec3{600, 0, -782});
    // One and a half times 2,000 over 10 kg: 300 units a second along x. The ground's friction
    // stops it, here by turning it over onto its side, 50 units above its origin.
    session.run_until(1050);
    CHECK(position(session, "box")[0] > 610);
    CHECK(position(session, "box")[0] < 615.1f);
    session.run_until(6000);
    const game::Vec3 pushed = position(session, "box");
    CHECK(pushed[0] > 640);
    CHECK(pushed[0] < 720);
    CHECK(std::abs(pushed[1]) < 1);
    CHECK(std::abs(pushed[2] + 732) < 2);
    CHECK(with_word(world.trace, "rest #204 'box'").size() == 1);

    // The spare was set falling and pushed in the callback that failed on the walker: both hold.
    CHECK(with_word(world.trace, "2.000 error mod:").size() == 1);
    CHECK(with_word(world.trace, "2.000 error mod:")[0].ends_with("#206 'walker' is a person or vehicle, whose falling is not implemented in 'GameObject::UnfreezePhysics'"));
    CHECK(position(session, "spare")[1] < -50);
    CHECK(position(session, "spare")[2] < -700);
    CHECK(session.failed());
}

TEST_CASE("UnfreezePhysics and ApplyForce fail on an object without a body and on a body other than 0") {
    const Root root("openem4-rigid-refusals");
    prepare(root, R"(
object Site : MissionScript
{
	Site() {}
	void Start() { Mission::StartSingleTimer("sign", 1.f); Mission::StartSingleTimer("body", 2.f); }
	void OnTimer(const char *timer, float time)
	{
		if (timer == "sign")
		{
			GameObjectList signs = Game::GetGameObjects("sign");
			signs.GetObject(0)->UnfreezePhysics();
		}
		else
		{
			GameObjectList boxes = Game::GetGameObjects("box");
			GameObject box = *boxes.GetObject(0);
			box.ApplyForce(1, box.GetPosition(), Vector(1.f, 0, 0));
		}
	}
};
)");
    game::Session session({root.path}, site(), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    session.run_until(3000);
    const std::vector<std::string> errors = with_word(session.world().trace, " error mod:");
    REQUIRE(errors.size() == 2);
    CHECK(errors[0].ends_with("#205 'sign' has no body: its prototype has no physics shape, or the map no navigation in 'GameObject::UnfreezePhysics'"));
    CHECK(errors[1].ends_with("body 1 of #204 'box', which has one body, 0 in 'GameObject::ApplyForce'"));
    CHECK_FALSE(session.world().registry.all_of<game::Falling>(session.find_object("box")));
}

TEST_CASE("SetPhysicsFriction holds a pushed box back, in the unit of its prototype's friction") {
    const Root root("openem4-rigid-friction");
    const auto pushed = [&](std::string_view set) {
        prepare(root, with_settings(set));
        game::Session session({root.path}, site(), "site");
        session.load_mission("mod:Scripts/Game/Mission/site.script");
        session.run_until(1000);
        if (!set.empty()) {
            CHECK(with_word(session.world().trace, " friction ") == std::vector<std::string>{"0.500 friction 9000000.000 of #204 'box'"});
            CHECK(session.capture().find("\n  body friction 4b095440 response 00000000 mode 0\n") != std::string::npos);
        }
        session.run_until(6000);
        CHECK(with_word(session.world().trace, "rest #204 'box'").size() == 1);
        return position(session, "box")[0] - 600;
    };
    // The prototype's 30 against mission 14's 9,000,000: a friction of 0.3 against 1.
    const float plain = pushed("");
    const float held = pushed("mBox.SetPhysicsFriction(9000000.f);");
    CHECK(plain > 20);
    CHECK(held > 0);
    CHECK(held < plain * 0.75f);
}

TEST_CASE("An object that responds by forces throws a falling body back up, which otherwise lies where it fell; a person takes the setting too") {
    const Root root("openem4-rigid-response");
    // Neither the beam nor the crate bounces, and the beam meets the crate's top at 2.25 s.
    const auto beam_after = [&](std::string_view set) {
        prepare(root, with_settings(set));
        game::Session session({root.path}, moved("beam", {60, 0, -282}), "site");
        session.load_mission("mod:Scripts/Game/Mission/site.script");
        session.run_until(2300);
        float highest = position(session, "beam")[2];
        while (session.world().now_ms < 4000) {
            session.run_until(session.world().now_ms + 50);
            highest = std::max(highest, position(session, "beam")[2]);
        }
        session.run_until(8000);
        return std::tuple{highest, position(session, "beam"), session.world().trace};
    };
    const auto lies_on_crate = [](const game::Vec3& at) { return std::abs(at[0] - 60) < 5 && at[2] > -684 && at[2] < -680; };
    const auto [low, resting, plain_trace] = beam_after("");
    CHECK(low < -670);
    CHECK(lies_on_crate(resting));
    const auto [high, landed, trace] = beam_after("mCrate.SetCollisionResponseByForces(50.f);\nmWalker.SetCollisionResponseByForces(5.f);");
    CHECK(with_word(trace, "response by forces") == std::vector<std::string>{"0.500 response by forces 50.000 of #202 'crate'", "0.500 response by forces 5.000 of #206 'walker'"});
    CHECK(high > -620);
    CHECK(lies_on_crate(landed));
}

TEST_CASE("SetCollisionMode keeps a body from meeting anything, from being stopped by what it meets, or from meeting the ground") {
    const Root root("openem4-rigid-modes");
    const auto run = [&](std::string_view set) {
        prepare(root, with_settings(set));
        game::Session session({root.path}, site(), "site");
        session.load_mission("mod:Scripts/Game/Mission/site.script");
        session.run_until(4000);
        return std::pair{std::array{position(session, "beam"), position(session, "spare")}, session.world().trace};
    };
    SECTION("none") {
        const auto [at, trace] = run("mSpare.SetCollisionMode(PHYSIC_COLLISION_NONE);");
        CHECK(with_word(trace, "collision mode") == std::vector<std::string>{"0.500 collision mode none of #203 'spare'"});
        CHECK(at[1][2] < -1000);
        CHECK(with_word(trace, "#203 'spare' and").empty());
    }
    SECTION("no response") {
        // Through the crate and the ground, the crate's touch still told.
        const auto [at, trace] = run("mBeam.SetCollisionMode(PHYSIC_COLLISION_NORESPONSE);");
        CHECK(at[0][2] < -1000);
        CHECK(with_word(trace, " enter Site::OnCollision(#201 'beam', #202 'crate')").size() == 1);
        CHECK(with_word(trace, " touch #201 'beam' and #202 'crate'").size() == 1);
    }
    SECTION("no world") {
        // The beam lands on the crate; the spare, with only the ground below, falls through it.
        const auto [at, trace] = run("mBeam.SetCollisionMode(PHYSIC_COLLISION_NOWORLD);\nmSpare.SetCollisionMode(PHYSIC_COLLISION_NOWORLD);");
        CHECK(at[0][2] > -684);
        CHECK(at[0][2] < -680);
        CHECK(at[1][2] < -1000);
    }
    SECTION("all, after none") {
        const auto [at, trace] = run("mSpare.SetCollisionMode(PHYSIC_COLLISION_NONE);\nmSpare.SetCollisionMode(PHYSIC_COLLISION_ALL);");
        // It may come to rest on another of its sides, 20 units above its origin.
        CHECK(at[1][2] > -784);
        CHECK(at[1][2] < -760);
    }
    SECTION("modes not established fail") {
        const auto [at, trace] = run("mBox.SetCollisionMode(PHYSIC_COLLISION_NOINTERNALBODIES);");
        const std::vector<std::string> errors = with_word(trace, "0.500 error mod:");
        REQUIRE(errors.size() == 1);
        CHECK(errors[0].ends_with("PHYSIC_COLLISION_NOINTERNALBODIES is not implemented: what it leaves out is not established in 'GameObject::SetCollisionMode'"));
    }
}

TEST_CASE("Body settings fail on an object without a body, and a failed callback keeps them") {
    const Root root("openem4-rigid-settings-kept");
    prepare(root, with_settings("GameObjectList signs = Game::GetGameObjects(\"sign\");\nsigns.GetObject(0)->SetPhysicsFriction(1.f);",
                                "mCrate.SetCollisionResponseByForces(50.f);\nmBox.SetPhysicsFriction(9000000.f);\nmSpare.SetCollisionMode(PHYSIC_COLLISION_NONE);"));
    game::Session session({root.path}, site(), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    session.run_until(1950);
    const std::string before = session.capture();
    session.run_until(2000);
    const std::vector<std::string>& trace = session.world().trace;
    const std::vector<std::string> errors = with_word(trace, " error mod:");
    REQUIRE(errors.size() == 2);
    CHECK(errors[0].ends_with("#205 'sign' has no body: its prototype has no physics shape, or the map no navigation in 'GameObject::SetPhysicsFriction'"));
    CHECK(errors[1].starts_with("2.000 error "));
    CHECK(before.find("  body ") == std::string::npos);
    CHECK(session.capture().find("\n  body friction 4b095440 ") != std::string::npos);
    // The spare meets nothing any more, and falls through the ground.
    session.run_until(4000);
    CHECK(position(session, "spare")[2] < -1000);
}

TEST_CASE("A falling object that hits a person is told to OnCollision, which may injure it") {
    const Root root("openem4-rigid-person");
    prepare(root, R"(
object Site : MissionScript
{
	Site() {}
	void Start() { Mission::StartSingleTimer("drop", 1.f); }
	void OnTimer(const char *timer, float time)
	{
		GameObjectList beams = Game::GetGameObjects("beam");
		beams.GetObject(0)->UnfreezePhysics();
	}
	void OnCollision(GameObject *a, GameObject *b)
	{
		if (b->GetType() == ACTOR_PERSON)
		{
			Person p(b);
			if (!p.IsInjured())
				p.Injure(INJUREREASON_UNKNOWN, true);
		}
	}
};
)");
    // Mission 01's OnCollision injures a worker the debris hit, as this one does.
    game::Session session({root.path}, moved("beam", {-1000, 0, -282}), "site");
    session.load_mission("mod:Scripts/Game/Mission/site.script");
    session.run_until(6000);
    const std::vector<std::string>& trace = session.world().trace;
    const std::vector<std::string> told = with_word(trace, " enter Site::OnCollision(");
    REQUIRE(told.size() == 2);
    CHECK(told[0].ends_with(" enter Site::OnCollision(#201 'beam', #206 'walker') [load 1]"));
    CHECK(told[1].ends_with(" enter Site::OnCollision(#206 'walker', #201 'beam') [load 1]"));
    CHECK(session.world().registry.get<game::Traits>(session.find_object("walker")).injured);
    CHECK_FALSE(session.failed());
}

TEST_CASE("Falling and pushed objects give the same trace and capture at any frame rate, game speed and worker count") {
    using std::chrono::nanoseconds;
    const Root root("openem4-rigid-rates");
    struct Result {
        std::vector<std::string> trace;
        std::string capture;
        bool operator==(const Result&) const = default;
    };
    // The collapse, and the beam thrown back by the crate's response, with the other settings.
    const std::pair<std::string, content::E4mMap> cases[]{
        {std::string(collapse), site()},
        {with_settings("mCrate.SetCollisionResponseByForces(50.f);\nmBox.SetPhysicsFriction(9000000.f);\nmSpare.SetCollisionMode(PHYSIC_COLLISION_NOWORLD);"), moved("beam", {60, 0, -282})},
    };
    for (const auto& [mission, map] : cases) {
        prepare(root, mission);
        const auto run = [&](const std::function<void(game::Session&)>& drive, jobs::Scheduler* scheduler = nullptr) {
            game::Session session({root.path}, map, "site", scheduler);
            session.load_mission("mod:Scripts/Game/Mission/site.script");
            drive(session);
            REQUIRE(session.world().now_ms == 4000);
            return Result{session.world().trace, session.capture()};
        };
        const Result reference = run([](game::Session& session) { session.run_until(4000); });
        REQUIRE(reference.capture.find("  falling turned ") != std::string::npos);
        for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{16}}) {
            jobs::Scheduler scheduler(workers);
            for (const int speed : {1, 2}) {
                for (const nanoseconds interval : {nanoseconds(33'333'333), nanoseconds(6'944'444), nanoseconds(117'000'000)}) {
                    INFO(workers << " workers at speed " << speed << ", frames of " << interval.count() << " ns");
                    CHECK(run(
                              [&](game::Session& session) {
                                  session.set_speed(speed);
                                  while (session.world().now_ms < 4000) session.frame(interval, 4000);
                              },
                              &scheduler) == reference);
                }
            }
        }
    }
}

TEST_CASE("A world saved while bodies fall and a force is due resumes as if it had not stopped") {
    const Root root("openem4-rigid-save");
    prepare(root, collapse);
    content::E4mMap map = site();
    for (const std::size_t workers : {std::size_t{0}, std::size_t{4}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        game::Session session({root.path}, map, "site", &scheduler);
        session.run_until(1000);
        game::World& world = session.world();
        game::unfreeze(world, session.find_object("beam"));
        game::Vec3 at = position(session, "box");
        at[2] += 50;
        game::apply_force(world, session.find_object("box"), at, {400, 0, 0});
        // The force is due at the next step.
        check_resume(session, {root.path}, map, "site", 1300, &scheduler);
        REQUIRE(session.capture().find("  falling") != std::string::npos);
        // Mid-fall, and again once all has come to rest.
        check_resume(session, {root.path}, map, "site", 8000, &scheduler);
        CHECK(with_word(world.trace, "rest #201 'beam'").size() == 1);
        check_resume(session, {root.path}, map, "site", 9000, &scheduler);
    }
}
