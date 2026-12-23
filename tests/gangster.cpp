#include "content/e4m.hpp"
#include "game/session.hpp"
#include "jobs/scheduler.hpp"
#include "resume.hpp"
#include <catch2/catch_test_macros.hpp>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

// Armed persons: shooting, the gangsters' attacks, resorting, aiming and drawing a pistol. The
// rules are chosen without evidence (probe 49); these tests pin what gangster.hpp states.
namespace {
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

constexpr std::string_view street_mission = R"(
int gHits;
int gShooter;
int gTarget;
float gHitX;
int gShootHeard;
int gShootTarget;

object Street : MissionScript
{
	Street() { gHits = 0; gShootHeard = 0; }
	bool OnHit(GameObject *Shooter, GameObject *HitObject, Vector *point)
	{
		gHits = gHits + 1;
		gShooter = Shooter->GetID();
		gTarget = HitObject->GetID();
		gHitX = point->x;
		return true;
	}
	ActionCallbackResult OnPreAction(const char *Action, ActionCallback *Data)
	{
		if (StrCompare(Action, "EActionShoot") == 0)
		{
			gShootHeard = gShootHeard + 1;
			gShootTarget = Data->Parameters[0].iValue;
		}
		return ACTION_CONTINUE;
	}
};
)";

constexpr std::string_view street_orders = R"(
bool gAiming;
bool gResorting;
bool gShooting;
int gArmed;
int gType;

object Attack : CommandScript
{
	Attack() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		p.SetShootPower(400.f);
		p.SetBehaviour(BEHAVIOUR_GANGSTER_ATTACKSQUAD);
	}
};
object Brave : CommandScript
{
	Brave() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetShootAtPsychologist(true); }
};
object Fire : CommandScript
{
	Fire() { SetValidTargets(ACTOR_PERSON | ACTOR_VEHICLE | ACTOR_OBJECT); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionShoot(ACTION_NEWLIST, Target); }
};
object Armour : CommandScript
{
	Armour() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		p.SetResistance(INJUREREASON_SHOT, 40.f);
		p.SetNeverResort(true);
	}
};
object Draw : CommandScript
{
	Draw() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionEquipWeapon(ACTION_NEWLIST, true); }
};
object Holster : CommandScript
{
	Holster() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionEquipWeapon(ACTION_NEWLIST, false); }
};
object Aim : CommandScript
{
	Aim() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionPrepareAim(ACTION_NEWLIST); }
};
object AimEnd : CommandScript
{
	AimEnd() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Caller->PushActionAimEnd(ACTION_NEWLIST); }
};
object Check : CommandScript
{
	Check() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		gAiming = Caller->IsAiming();
		gResorting = p.IsResorting();
		gShooting = Caller->IsCurrentAction("EActionShoot");
		gArmed = 0;
		if (Caller->GetEquipment() == EQUIP_PISTOL) gArmed = 1;
		if (Caller->GetEquipment() == EQUIP_RIFLE) gArmed = 2;
	}
};
object Getaway : CommandScript
{
	Getaway() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		v.SetVehicleRole(VT_GANGSTER_GETAWAY);
		v.SetAutoShoot(false);
		gType = v.GetVehicleType();
	}
};
object Steal : CommandScript
{
	Steal() { SetValidTargets(ACTOR_VEHICLE); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Target);
		v.SetVehicleRole(VT_GANGSTER_GETAWAY);
		v.SetAutoShoot(true);
	}
};
object Muddle : CommandScript
{
	Muddle() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		p.SetShootFrequency(250.f);
		p.SetShootRange(3.f);
		p.SetCivilsFleeRange(0.f);
		p.SetNeverResort(true);
		Person t(Target);
		p.SetPrimaryTarget(&t);
		p.SetRole(ROLE_CIVILIAN);
		p.SetBehaviour(BEHAVIOUR_GANGSTER_ATTACKALL);
		p.SetBehaviour(BEHAVIOUR_GANGSTER_FISTFIGHT);
	}
};
)";

content::E4mObject person(std::uint32_t id, std::string name, float x, float y, std::uint32_t role, std::uint32_t equipment = 0) {
    content::E4mObject object{};
    object.type = 16;
    object.id = id;
    object.name = std::move(name);
    object.prototype = "mod:Prototypes/" + object.name + ".e4p";
    object.position = {x, y, -782};
    object.rotation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    object.commands = {"Attack", "Brave", "Fire", "Armour", "Draw", "Holster", "Aim", "AimEnd", "Check", "Getaway", "Steal", "Muddle"};
    object.role = role;
    object.equipment = equipment;
    return object;
}

// A flat map at z -782. The crook is a gangster with a pistol whose map block gives a shoot range
// of 10 (500 units), a civils flee range of 5 (250) and the behaviour of an unarmed civilian: the psychologist stands 100 from it, the
// cop 300, the second cop 800 and the walker 200. Far off stand a sniper with a rifle who behaves
// so too, an unarmed officer, a bystander and a van.
content::E4mMap street() {
    content::E4mMap map;
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    map.objects.push_back(person(701, "crook", 0, 0, 3, 0x40));
    map.objects.back().gangster = content::E4mGangster{20, 10, 45, 100, 1000, 120, 5, 5};
    map.objects.push_back(person(702, "cop", 300, 0, 2));
    map.objects.push_back(person(703, "cop2", 800, 0, 2));
    map.objects.push_back(person(704, "walker", 0, 200, 1));
    map.objects.push_back(person(705, "shrink", 100, 0, 2));
    map.objects.push_back(person(706, "sniper", 5000, 0, 3, 0x80));
    map.objects.back().gangster = content::E4mGangster{15, 18, 45, 100, 1000, 120, 5, 30};
    map.objects.push_back(person(707, "officer", 5000, 300, 2));
    map.objects.push_back(person(709, "bystander", 5000, 200, 1));
    content::E4mObject van = person(708, "van", 5000, -500, 0);
    van.type = 8;
    map.objects.push_back(van);
    return map;
}

void prepare(const Root& root) {
    root.put("Scripts/Game/Command/street.script", street_orders);
    root.put("Scripts/Game/Mission/street.script", street_mission);
    root.put("Units/Personnel/Test/010PROFILER/unit.xml",
             "<unit id=\"PROFILER\"><freeplay><missions value=\"22\"><prototypes><prototype name=\"mod:Prototypes/shrink.e4p\" level=\"0\"/></prototypes>"
             "<price value=\"25\" /><space value=\"1\" /></missions></freeplay></unit>");
}

std::vector<std::string> with_word(const std::vector<std::string>& lines, std::string_view word) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.find(word) != std::string::npos) kept.push_back(line);
    }
    return kept;
}

// The value a capture gives a script global, as "name = value".
std::string global(const std::string& capture, std::string_view name) {
    const std::size_t at = capture.find("  " + std::string(name) + " = ");
    REQUIRE(at != std::string::npos);
    return capture.substr(at + 2, capture.find('\n', at) - at - 2);
}

// The capture's line for an entity named so, and the indented lines under it.
std::string entity_lines(const std::string& capture, std::string_view name) {
    const std::size_t at = capture.find("'" + std::string(name) + "' 'mod:");
    REQUIRE(at != std::string::npos);
    std::size_t end = capture.find('\n', at);
    while (capture.compare(end + 1, 2, "  ") == 0) end = capture.find('\n', end + 1);
    const std::size_t begin = capture.rfind('\n', at) + 1;
    return capture.substr(begin, end - begin);
}

std::string hex(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", std::bit_cast<std::uint32_t>(value));
    return text;
}

void issue_now(game::Session& session, std::string_view command, std::string_view caller, std::string_view target) {
    session.issue(command, caller, target);
    session.run_until(session.world().now_ms);
}
}

TEST_CASE("A gangster set to attack the squad shoots the nearest officer in range at its shoot frequency until it is injured, the mission hears each hit, and civilians near it resort") {
    const Root root("openem4-gangster-attack");
    prepare(root);
    game::Session session({root.path}, street(), "street");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/street.script");
    const game::World& world = session.world();
    // The map's block is read as given.
    CHECK(entity_lines(session.capture(), "crook").ends_with("\n  armed reaction 41a00000 range 41200000 spread 42340000 power 42c80000 frequency 1000 sight 42f00000 flee 40a00000 behaviour 5"));
    // Behaving as a civilian it attacks no one.
    session.run_until(1000);
    CHECK(with_word(world.trace, "attack ").empty());

    // 400 a shot takes the cop's 1000 health in three shots, a second apart; the psychologist,
    // nearer, is passed over, and the second cop stands beyond the 500 units of the shoot range.
    // The mission hears of the shooting by the engine's name, and of each hit after it took effect.
    // It looks for one to attack every fifth tick.
    session.issue("Attack", "crook", "crook", 1000);
    session.issue("Check", "walker", "walker", 2000);
    session.run_until(4000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "'crook'") == std::vector<std::string>{
              "1.000 issue Attack [load 1 mod:Scripts/Game/Command/street.script from root 0] to #701 'crook' at #701 'crook'",
              "1.000 enter Attack::PushActions(#701 'crook', #701 'crook', 0) [load 1]",
              "1.000 shoot power of #701 'crook' set to 400.000",
              "1.000 behaviour of #701 'crook' set to BEHAVIOUR_GANGSTER_ATTACKSQUAD",
              "1.250 attack #701 'crook': #702 'cop'",
              "1.250 push #701 'crook' action 1 shoot at #702 'cop' append queue [1]",
              "1.300 start #701 'crook' action 1 shoot at #702 'cop'",
              "1.300 enter Street::OnPreAction('EActionShoot', #701 'crook' action 1) [load 2]",
              "1.350 shot #701 'crook' at #702 'cop' for 400.00",
              "1.350 hurt #702 'cop' by 400.00 (INJUREREASON_SHOT by #701 'crook'): health 600.00",
              "1.350 enter Street::OnHit(#701 'crook', #702 'cop') [load 2]",
              "2.350 shot #701 'crook' at #702 'cop' for 400.00",
              "2.350 hurt #702 'cop' by 400.00 (INJUREREASON_SHOT by #701 'crook'): health 200.00",
              "2.350 enter Street::OnHit(#701 'crook', #702 'cop') [load 2]",
              "3.350 shot #701 'crook' at #702 'cop' for 400.00",
              "3.350 hurt #702 'cop' by 400.00 (INJUREREASON_SHOT by #701 'crook'): health 0.00",
              "3.350 enter Street::OnHit(#701 'crook', #702 'cop') [load 2]",
              "3.400 stop shooting #701 'crook': #702 'cop' is injured",
              "3.400 finish #701 'crook' action 1 shoot",
          });
    CHECK(with_word(world.trace, "resort ") == std::vector<std::string>{"1.050 resort #704 'walker'", "1.350 resort #702 'cop'"});
    // The cop screams shot as the third shot injures it.
    std::vector<std::string> screams;
    for (const game::Presented& call : session.presented()) {
        if (call.call == "scream") screams.push_back(std::to_string(call.ms) + " " + std::get<std::string>(call.arguments.at(0)) + " " + game::label(world, *call.object));
    }
    CHECK(screams == std::vector<std::string>{"3350 shot #702 'cop'"});
    const std::string capture = session.capture();
    CHECK(global(capture, "gHits") == "gHits = int 3");
    CHECK(global(capture, "gShooter") == "gShooter = int 701");
    CHECK(global(capture, "gTarget") == "gTarget = int 702");
    CHECK(global(capture, "gHitX") == "gHitX = float " + hex(300));
    CHECK(global(capture, "gShootHeard") == "gShootHeard = int 1");
    CHECK(global(capture, "gShootTarget") == "gShootTarget = int 702");
    CHECK(global(capture, "gResorting") == "gResorting = true");
    // The walker resorts for 5 s after it last stood near the attacker, the cop after it was hit.
    CHECK(entity_lines(capture, "walker").ends_with(" resorts until 9000"));
    CHECK(entity_lines(capture, "cop").find("  armed reaction 41700000 range 41900000 spread 42340000 power 43480000 frequency 1000 sight 42f00000 flee 41f00000 behaviour -1 resorts until 8350") !=
          std::string::npos);

    // Allowed to, it shoots the psychologist next.
    session.issue("Brave", "crook", "crook", 4000);
    session.run_until(4300);
    CHECK(with_word(world.trace, "attack ").back() == "4.250 attack #701 'crook': #705 'shrink'");
}

TEST_CASE("A script's shot takes the shoot power less the shot resistance, a person that never resorts does not, and only a person holding a weapon shoots, at a person") {
    const Root root("openem4-gangster-shot");
    prepare(root);
    game::Session session({root.path}, street(), "street");
    session.load_commands();
    const game::World& world = session.world();
    session.issue("Armour", "bystander", "bystander", 500);
    session.issue("Fire", "sniper", "bystander", 1000);
    session.issue("Check", "sniper", "sniper", 1500);
    session.issue("Fire", "officer", "bystander", 1000);
    session.run_until(3000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "'bystander' by") == std::vector<std::string>{
              "1.100 hurt #709 'bystander' by 60.00 (INJUREREASON_SHOT by #706 'sniper'): health 940.00",
              "2.100 hurt #709 'bystander' by 60.00 (INJUREREASON_SHOT by #706 'sniper'): health 880.00",
          });
    CHECK(with_word(world.trace, "'officer' action").back() == "1.050 fail #707 'officer' action 2 shoot: it holds nothing");
    CHECK(with_word(world.trace, "resort ").empty());
    std::string capture = session.capture();
    CHECK(global(capture, "gShooting") == "gShooting = true");
    CHECK(global(capture, "gArmed") == "gArmed = int 2");

    // A vehicle is not shot at: the call fails.
    const std::size_t before = world.trace.size();
    issue_now(session, "Fire", "sniper", "van");
    CHECK(session.failed());
    CHECK(with_word(std::vector(world.trace.begin() + static_cast<std::ptrdiff_t>(before), world.trace.end()), "error ").front() ==
          "3.000 error mod:Scripts/Game/Command/street.script:26:92: shooting at #708 'van' is not implemented: only persons and objects are shot at in 'GameObject::PushActionShoot'");
}

TEST_CASE("A shot at an object is over after one, and the mission hears what it hit") {
    const Root root("openem4-gangster-object");
    prepare(root);
    content::E4mMap map = street();
    content::E4mObject board = person(710, "board", 5000, 600, 0);
    board.type = 2;
    map.objects.push_back(board);
    game::Session session({root.path}, map, "street");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/street.script");
    session.issue("Fire", "sniper", "board", 1000);
    session.run_until(3000);
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(session.world().trace, "shot #706") == std::vector<std::string>{"1.100 shot #706 'sniper' at #710 'board'"});
    CHECK(with_word(session.world().trace, "finish #706") == std::vector<std::string>{"1.100 finish #706 'sniper' action 1 shoot"});
    const std::string capture = session.capture();
    CHECK(global(capture, "gHits") == "gHits = int 1");
    CHECK(global(capture, "gTarget") == "gTarget = int 710");
}

TEST_CASE("A person draws a pistol and puts it away, a rifleman aims and stops, and one without a rifle cannot aim") {
    const Root root("openem4-gangster-weapons");
    prepare(root);
    game::Session session({root.path}, street(), "street");
    session.load_commands();
    const game::World& world = session.world();
    // An action starts at the tick after its push.
    const auto order = [&](std::string_view command, std::string_view who) {
        session.issue(command, who, who);
        session.run_until(world.now_ms + 50);
    };
    const auto check = [&](std::string_view who) {
        issue_now(session, "Check", who, who);
        const std::string capture = session.capture();
        return global(capture, "gAiming") + ", " + global(capture, "gArmed");
    };
    order("Draw", "officer");
    CHECK(check("officer") == "gAiming = false, gArmed = int 1");
    order("Aim", "officer");
    CHECK(check("officer") == "gAiming = false, gArmed = int 1");
    order("Holster", "officer");
    CHECK(check("officer") == "gAiming = false, gArmed = int 0");
    order("Aim", "sniper");
    CHECK(check("sniper") == "gAiming = true, gArmed = int 2");
    order("Draw", "sniper");
    order("AimEnd", "sniper");
    CHECK(check("sniper") == "gAiming = false, gArmed = int 2");
    REQUIRE_FALSE(session.failed());
    CHECK(with_word(world.trace, "equip #707") == std::vector<std::string>{"0.050 equip #707 'officer' with pistol (action 1)", "0.150 unequip #707 'officer': pistol (action 3)"});
    CHECK(with_word(world.trace, " failed: ") == std::vector<std::string>{"0.100 aim #707 'officer' failed: it holds no rifle", "0.250 draw a pistol #706 'sniper' failed: it holds rifle"});
    CHECK(with_word(world.trace, "aiming #706") == std::vector<std::string>{"0.300 end aiming #706 'sniper' (action 6)"});
}

TEST_CASE("A van's role answers for its type, nothing shoots from it, and a script gives a gangster settings, a role, a target and a behaviour") {
    const Root root("openem4-gangster-settings");
    prepare(root);
    game::Session session({root.path}, street(), "street");
    session.load_commands();
    const game::World& world = session.world();
    issue_now(session, "Muddle", "crook", "cop2");
    REQUIRE_FALSE(session.failed());
    CHECK(entity_lines(session.capture(), "crook")
              .ends_with("\n  armed reaction 41a00000 range 40400000 spread 42340000 power 42c80000 frequency 250 sight 42f00000 flee 00000000 behaviour 7 never resorts primary 3"));
    issue_now(session, "Steal", "crook", "van");
    CHECK(with_word(world.trace, "not implemented") == std::vector<std::string>{
              "0.000 error mod:Scripts/Game/Command/street.script:90:17: shooting from #708 'van' is not implemented in 'Vehicle::SetAutoShoot'",
          });
    issue_now(session, "Getaway", "crook", "van");
    const std::string capture = session.capture();
    CHECK(global(capture, "gType") == "gType = int 28");
    CHECK(entity_lines(capture, "van").find(" vehicle role 28") != std::string::npos);
}

// Written for these tests: a gangster's behaviour, the squad and the police among lists and near
// an object, and persons by role.
constexpr std::string_view survey_orders = R"(
bool gCivil;
bool gAttacking;
bool gWalkersSquad;
bool gWalkersNonSquad;
bool gShrinkSquad;
bool gShrinkPolice;
bool gCopsPolice;
bool gSquadNear;
bool gPoliceNear;
bool gPoliceFurther;
int gSquads;
int gGangsters;
int gCopBehaviour;

object Survey : CommandScript
{
	Survey() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Person p(Caller);
		gCivil = p.GetBehaviour() == BEHAVIOUR_GANGSTER_CIVILUNARMED;
		GameObjectList walkers("walker");
		GameObjectList shrinks("shrink");
		GameObjectList cops("cop");
		gWalkersSquad = walkers.ContainsSquad();
		gWalkersNonSquad = walkers.ContainsNonSquad();
		gShrinkSquad = shrinks.ContainsSquad();
		gShrinkPolice = shrinks.ContainsPoliceSquad();
		gCopsPolice = cops.ContainsPoliceSquad();
		gSquadNear = Caller->IsSquadInRange(150.f);
		gPoliceNear = Caller->IsPoliceSquadInRange(150.f);
		gPoliceFurther = Caller->IsPoliceSquadInRange(350.f);
		PersonList squad(ROLE_SQUAD);
		gSquads = squad.GetNumPersons();
		PersonList gangsters(ROLE_GANGSTER);
		gGangsters = gangsters.GetNumPersons();
		p.SetBehaviour(BEHAVIOUR_GANGSTER_ATTACKSQUAD);
		gAttacking = p.GetBehaviour() == BEHAVIOUR_GANGSTER_ATTACKSQUAD;
	}
};
object AskCop : CommandScript
{
	AskCop() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); gCopBehaviour = p.GetBehaviour(); }
};
)";

TEST_CASE("A gangster's behaviour is the map's until a script sets one, lists and objects find the squad and the police by their unit files, and persons are listed by role") {
    const Root root("openem4-gangster-survey");
    prepare(root);
    root.put("Scripts/Game/Command/survey.script", survey_orders);
    root.put("Units/Personnel/Police/010COP/unit.xml",
             "<unit id=\"COP\"><freeplay><missions value=\"22\"><prototypes><prototype name=\"mod:Prototypes/cop.e4p\" level=\"0\"/></prototypes>"
             "<price value=\"25\" /><space value=\"1\" /></missions></freeplay></unit>");
    game::Session session({root.path}, street(), "street");
    session.load_commands();
    const game::World& world = session.world();
    // The crook's box makes it an unarmed civilian; the psychologist, 100 away, is of the squad
    // but not the police; the cop, 300 away, is the police.
    issue_now(session, "Survey", "crook", "crook");
    REQUIRE_FALSE(session.failed());
    const std::string capture = session.capture();
    for (const char* kept : {"gCivil = true", "gAttacking = true", "gWalkersSquad = false", "gWalkersNonSquad = true", "gShrinkSquad = true", "gShrinkPolice = false",
                             "gCopsPolice = true", "gSquadNear = true", "gPoliceNear = false", "gPoliceFurther = true", "gSquads = int 4", "gGangsters = int 2"}) {
        CHECK(global(capture, std::string_view(kept).substr(0, std::string_view(kept).find(' '))) == kept);
    }
    // A person with no gangster box and no behaviour set has none to answer.
    issue_now(session, "AskCop", "cop", "cop");
    CHECK(with_word(world.trace, "the behaviour of #702 'cop' is not known: no script set one and the map gives it no gangster box").size() == 1);
}

TEST_CASE("An attack gives the same trace and captures at any frame rate, game speed and worker count") {
    const Root root("openem4-gangster-everywhere");
    prepare(root);
    using std::chrono::nanoseconds;
    const auto play = [&](jobs::Scheduler* jobs, nanoseconds interval, int speed) {
        game::Session session({root.path}, street(), "street", jobs);
        session.load_commands();
        session.load_mission("mod:Scripts/Game/Mission/street.script");
        session.issue("Attack", "crook", "crook", 1000);
        session.issue("Fire", "sniper", "bystander", 1500);
        session.issue("Brave", "crook", "crook", 3500);
        std::vector<std::string> record;
        const auto to = [&](std::int64_t until) {
            if (interval == nanoseconds(0)) return session.run_until(until);
            session.set_speed(speed);
            while (session.world().now_ms < until) session.frame(interval, until);
        };
        to(2500);
        record.push_back(session.capture());
        to(8000);
        record.push_back(session.capture());
        record.insert(record.end(), session.world().trace.begin(), session.world().trace.end());
        return record;
    };
    const std::vector<std::string> reference = play(nullptr, nanoseconds(0), 1);
    for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) {
        jobs::Scheduler scheduler(workers);
        INFO(workers << " workers");
        CHECK(play(&scheduler, nanoseconds(0), 1) == reference);
        CHECK(play(&scheduler, nanoseconds(16'666'667), 1) == reference);
        CHECK(play(&scheduler, nanoseconds(6'944'444), 2) == reference);
    }
}

namespace {
constexpr std::string_view brawl_orders = R"(
object Stone : CommandScript
{
	Stone() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetBehaviour(BEHAVIOUR_GANGSTER_THROWSTONES); }
};
object Brawl : CommandScript
{
	Brawl() { SetValidTargets(ACTOR_PERSON); }
	void PushActions(GameObject *Caller, Actor *Target, int childID) { Person p(Caller); p.SetBehaviour(BEHAVIOUR_GANGSTER_FISTFIGHT); }
};
)";
}

TEST_CASE("A gangster throws a stone every 210 ticks and a fist fighter goes to its target, who fights back until one is injured, the same from a save") {
    const Root root("openem4-gangster-brawl");
    prepare(root);
    root.put("Scripts/Game/Command/brawl.script", brawl_orders);
    content::E4mMap map = street();
    for (content::E4mObject& object : map.objects) object.commands = {"Stone", "Brawl"};
    game::Session session({root.path}, map, "street");
    session.load_commands();
    const game::World& world = session.world();

    SECTION("stones") {
        issue_now(session, "Stone", "crook", "crook");
        session.run_until(1500);
        check_resume(session, {root.path}, map, "street", 22000);
        CHECK(with_word(world.trace, "hurt ") == std::vector<std::string>{
                  "0.250 hurt #702 'cop' by 10.00 (a stone of #701 'crook'): health 990.00",
                  "10.750 hurt #702 'cop' by 10.00 (a stone of #701 'crook'): health 980.00",
                  "21.250 hurt #702 'cop' by 10.00 (a stone of #701 'crook'): health 970.00",
              });
    }
    SECTION("fists") {
        issue_now(session, "Brawl", "crook", "crook");
        session.run_until(6000);
        CHECK(with_word(world.trace, "attack ") == std::vector<std::string>{"2.800 attack #701 'crook': #702 'cop'"});
        const std::string capture = session.capture();
        CHECK(capture.find(" fight ") != std::string::npos);
        check_resume(session, {root.path}, map, "street", 60000);
        // With the first officer down it goes on to the second.
        CHECK(with_word(world.trace, "stop fighting") == std::vector<std::string>{
                  "27.350 stop fighting #702 'cop': it is injured",
                  "27.400 stop fighting #701 'crook': #702 'cop' is injured",
                  "33.550 stop fighting #701 'crook': it is injured",
                  "33.550 stop fighting #703 'cop2': #701 'crook' is injured",
              });
    }
}
