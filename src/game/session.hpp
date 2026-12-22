#pragma once
#include "content/e4m.hpp"
#include "content/strings.hpp"
#include "content/units.hpp"
#include "game/animate.hpp"
#include "game/freeplay.hpp"
#include "game/world.hpp"
#include "jobs/scheduler.hpp"
#include "script/runtime.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace game {
// A loaded script file.
struct Load {
    std::string logical;
    std::size_t root = 0;  // The root that held the file, as an index into the session's roots.
    std::unique_ptr<script::Module> module;
};

// A CommandScript object as its set-up calls left it, which a constructor makes, and a CheckTarget
// for its priority.
struct Command {
    std::string name;
    std::size_t load = 0;  // Index into Session::loads().
    // The ACTOR_ kinds it takes a click on. A command that names none, as Data's FlyTo, takes any
    // its CheckTarget passes (chosen without evidence).
    std::int32_t valid_targets = -1;
    std::string icon, cursor;  // Its image files' names, empty for the command's own.
    // Commands of one CGROUP_ share a place in the command bar (offered); 0 for none.
    std::int32_t group = 0;
    bool group_leader = false;
    std::int32_t priority = 0;  // Which of those that take a right click it falls to: the highest.
    std::int32_t restrictions = 0, restrictions2 = 0;  // The RESTRICT_ and RESTRICT2_ bits.
    std::int32_t possible_callers = 0;                  // ACTOR_ bits, 0 for any.
    std::optional<std::int32_t> possible_equipment;     // EQUIP_ bits a person must hold one of, EQUIP_NONE for empty hands.
    std::int32_t possible_exists = 0;                   // CPE_ bits, of which the map must hold one.
    std::int32_t hose = 0;                              // CFN_NEEDED or CFN_FAIL: with or without a connected hose.
    std::int32_t giver = 0;                             // The OF_ bit an object must have for it, as a car that holds axes.
    bool stays_current = false;                         // Its icon stays chosen once it is given, as Data's Extinguish.
    bool double_clickable = false;                      // A double click on its unit gives it.

    // Whether a click on its icon alone gives it, the unit being its target (RESTRICT_SELFEXECUTE).
    bool self_executes() const { return restrictions < 0; }
};

// A vehicle to call: the ID of its unit, compared without case; the ground it goes to, or none to
// leave it at the meeting point, where it stops once it is on the map; and the unit IDs of its
// crew, of the persons its unit file names and as many as it has seats, or none for the crew the
// file gives it.
struct Calling {
    std::string unit;
    std::optional<std::array<float, 2>> to;
    std::optional<std::vector<std::string>> crew;
};

// A command as the command bar shows it for a unit.
struct Offer {
    std::size_t command = 0;  // Index into Session::commands().
    bool possible = false;    // Else its icon is disabled.
    bool equipment = false;   // It is in the equipment menu (CGROUP_GETEQUIPMENT).
};

// What the window's HUD shows, which the tutorial and the hints of the first missions ask about.
// Without a window none of it is open.
struct HudState {
    bool objectives = false, fire_department = false, ambulance = false, equipment = false;  // The windows and menu open.
    bool aiming = false;      // A vehicle sent with SEND TO waits for its target.
    std::string unit;         // The unit whose crew screen is open.
    std::int32_t crew = 0;    // How many persons it is to carry.
    std::string command;      // The command chosen in the command bar.
    bool operator==(const HudState&) const = default;
};
// It as the `openem4 run` option --hud takes it, as "fire-department,unit=RW,crew=2", or "none".
// Reading throws std::invalid_argument for anything else.
std::string to_text(const HudState& hud);
HudState read_hud(std::string_view text);

// A presentation call a script made, which a world without a window traces and otherwise ignores:
// music, sound, speech, help texts and the HUD. The sound player (src/audio) consumes them;
// nothing in the world reads them back.
struct Presented {
    std::int64_t ms = 0;  // Simulated time of the call.
    std::string call;     // As "Audio::PlaySample".
    // Text, numbers, truth values and positions (a Vector); any other value is empty.
    std::vector<std::variant<std::monostate, bool, std::int32_t, float, std::string, Vec3>> arguments;
    std::optional<Entity> object;  // The receiver of a method, as for GameObject::AttachSound.
    // What a call declared to return int returned: the number of the sound it started, from 1.
    std::int32_t result = 0;
};

// How a mission ended: by what its GetMissionState returned, MISSION_SUCCEEDED or MISSION_FAILED;
// running until then, and for a world without a mission.
enum class Outcome : std::uint8_t { running, succeeded, failed };

// Scripts running against a world built from a map: the host functions they reach, the commands
// and mission loaded from the content roots, and the loop that advances simulated time. Every
// callback, state change and script error goes to the world's trace, except an OnTrigger call
// that traces the same as the call for that object a tick before.
//
// A script error ends the callback it happens in, with every function it was in, and is traced.
// What the callback did before it stays, as on the original (third probe run).
//
// What scripts can set off at one tick boundary is bounded: at most 1,024 commands issued and
// 1,024 objects created by scripts. The call past a bound fails, naming it.
class Session {
public:
    // Registers the host functions and loads a world. Roots are in search order, the last being
    // the base installation, as content::Roots. Route jobs run on jobs, which must outlive the
    // session, or in serial mode on the session's thread without it.
    Session(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name, jobs::Scheduler* jobs = nullptr);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Builds a world from a map, after unloading the one loaded. The trace and the counts of
    // host functions run start again.
    void load_world(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name);
    // Runs the destructors of every loaded script, newest load first, then releases the world's
    // entities, scripts, commands, mission and timers. Handles from it stay invalid. The trace
    // keeps what the world wrote, and the unload, until the next load.
    //
    // Asked for while a script runs, from a host function or a route job on the session's
    // thread, the unload waits until that script returns; then it happens, and the call that
    // was running, such as run_until, returns: nothing after that callback in the tick runs.
    // load_world throws std::logic_error while scripts run.
    void unload_world();
    // Bumped by each load and unload.
    std::uint64_t generation() const;
    // Called before each host function a script runs, with its signature and arguments, so that
    // a harness can act while a callback runs.
    void on_host_call(std::function<void(std::string_view signature, const script::HostCall& call)> hook);

    // Loads a script through the content resolver. Throws content::Error if no root holds it and
    // script::Error if it does not parse, and std::logic_error if the world was unloaded while
    // its constructors ran.
    Load& load(std::string_view logical);
    // Loads every command file as the EngineProbe trace shows the original did: each file in
    // the first root's Scripts/Game/Command, then each file name in the next root's, and so on,
    // each looked up through all roots in order, so that a mod's file is read again in place of
    // a base file of the same name.
    void load_commands();
    // Loads a mission script and runs its Start.
    void load_mission(std::string_view logical);
    // The campaign mission that follows a mission that succeeded, by Specs/campaign.xml's order,
    // traced with the score it follows; none, with the reason traced, if the mission has not
    // succeeded, is no campaign mission or none follows it (session.cpp gives the rule). The caller
    // loads it with load_world, load_commands and load_mission; its money is its own budget.
    std::optional<content::CampaignMission> next_mission();
    // Whether the map is the campaign's tutorial, which is not scored and which the campaign's first
    // mission follows without a summary.
    bool tutorial() const;
    // The score of each campaign mission that has succeeded, by its index in Specs/campaign.xml, as
    // Save/campaignprogress.xml keeps them. Loading a world keeps them.
    const std::map<std::uint32_t, std::int32_t>& progress() const;
    // Starts freeplay's events on a freeplay map, by the endless parameter file and the scores of
    // Specs/freeplayparameters.xml (freeplay.hpp states the rules), with the scripts' random
    // numbers seeded with seed: one seed gives one run. Throws std::runtime_error on a campaign
    // mission and content::Error for a parameter file missing or unreadable.
    void start_freeplay(std::uint32_t seed);
    // Whether the map is a freeplay one, as none of the campaign's is.
    bool freeplay() const;
    // Freeplay's events once started, else null.
    const Freeplay* freeplay_events() const;
    // Issues a command as a click on the floor at (x, y) would; the ground gives z. It is stamped
    // with the first tick boundary at or after at_ms, by default the current time, and runs there
    // after the actions and timers of that time (session.cpp states the order). A name no object
    // has yet, as a called unit's before it arrives, is looked up when the order runs, which is
    // dropped, traced, if it still matches no single object. Throws std::runtime_error if several
    // objects have the caller's name, and std::invalid_argument for a time already passed.
    void issue(std::string_view command, std::string_view caller, float x, float y, std::optional<std::int64_t> at_ms = {});
    // Issues a command as a click on an object would, named as caller is.
    void issue(std::string_view command, std::string_view caller, std::string_view target, std::optional<std::int64_t> at_ms = {});
    // Orders a person or vehicle to (x, y) on the ground without a command: at the boundary, in
    // the commands' turn, a move replaces its queue as PushActionMove with ACTION_NEWLIST would.
    void move(std::string_view object, float x, float y, std::optional<std::int64_t> at_ms = {});
    // A caller or object named "selection", in any case, gives the order to each object selected
    // when it runs, in the order selected. select replaces the selection with the objects named,
    // in that order, at the boundary as the player's click would; none clears it.
    void select(const std::vector<std::string>& objects, std::optional<std::int64_t> at_ms = {});
    // Calls a vehicle, as the crew screen's SEND and SEND TO do: at the boundary, in the commands'
    // turn, the call is checked against the unit files, the map's entry points, the freeplay base
    // and the money, and charged or refused; on a campaign mission the unit arrives at its entry
    // point after World::campaign_travel_ms, in freeplay at once. Returns the call's number, from 1.
    std::uint32_t call(const Calling& calling, std::optional<std::int64_t> at_ms = {});
    // The vehicle unit of that ID with its default crew, to (x, y) on the ground.
    std::uint32_t call(std::string_view unit, float x, float y, std::optional<std::int64_t> at_ms = {}) { return call(Calling{std::string(unit), {{x, y}}, {}}, at_ms); }
    // Sends a vehicle home as the manual's return to base: at the boundary its queue is replaced
    // by a drive to its exit, after which it leaves the map with its occupants. A person is
    // refused, traced.
    void send_home(std::string_view object, std::optional<std::int64_t> at_ms = {});
    // Switches a vehicle's blue lights off if they are on and on if not, as Specs/keys.xml's
    // ToggleBL does to the selection: at the boundary, in the commands' turn. A person or object
    // is refused, traced.
    void toggle_blue_lights(std::string_view object, std::optional<std::int64_t> at_ms = {});
    // Moves the camera to the player's view at the boundary, which a cutscene or a script's
    // camera transition running then refuses, traced. Scripts read it with Camera::Get and
    // GetRotation.
    void set_camera(const View& view, std::optional<std::int64_t> at_ms = {});
    // The player's jump to the entry point, the Home key: at the boundary the view goes to look at
    // the target of the last unit called, and the mission's OnJumpToEntryPoint is called
    // (session.cpp gives the rule and when it is refused).
    void jump_to_entry(std::optional<std::int64_t> at_ms = {});
    // Tells the scripts what the HUD shows from the boundary on.
    void set_hud(const HudState& hud, std::optional<std::int64_t> at_ms = {});
    // The game string of the question the mission asks the player, as the tutorial's whether to
    // train, or empty. It stays open until the player's answer, given at the boundary: yes for its
    // OK button. An answer to no question is refused, traced.
    const std::string& notice() const;
    void answer_notice(bool yes, std::optional<std::int64_t> at_ms = {});
    // Whether the mission lets a called vehicle be sent to a point of the ground, as the tutorial
    // allows only one. Asking changes nothing, as takes.
    bool sends_to(float x, float y);
    // Cancels an object's orders at the boundary: every action in its queue is removed, a started
    // one aborted where the object stands.
    void cancel(std::string_view object, std::optional<std::int64_t> at_ms = {});
    // Sets an object burning at the boundary, in the commands' turn, as the scripts' Burn would:
    // every fire object of it that can burn ignites. For starting fires on installed maps.
    void burn(std::string_view object, std::optional<std::int64_t> at_ms = {});
    // Cancels a call at the boundary: before it is made it is dropped, charging nothing; while its
    // unit travels its charge is refunded; once the unit is on the map it is refused, traced.
    // Throws std::invalid_argument for a number no call has.
    void cancel_call(std::uint32_t call, std::optional<std::int64_t> at_ms = {});
    // Runs ticks until the given simulated time, and the commands stamped for it.
    void run_until(std::int64_t ms);
    // The frame driver: runs the ticks that the real time elapsed since the last frame makes
    // due at the game speed, none past until_ms, and the commands stamped for the current time.
    // Paused, it runs nothing. Real time beyond 250 ms in one frame is dropped: simulated time
    // falls behind, and every tick still runs whole. Returns the ticks run.
    std::size_t frame(std::chrono::nanoseconds elapsed, std::int64_t until_ms = std::numeric_limits<std::int64_t>::max());
    // Simulated time frames have made due that no tick has run yet: the next tick runs once it
    // reaches a step. For drawing between ticks.
    std::chrono::nanoseconds owed() const;
    void set_paused(bool paused);
    bool paused() const;
    // Ticks per tick of real time, from 1. Game speed changes the rate only, never the tick. The
    // baseline fits speed 2 doubling the rate; whether the original lengthens its step instead is
    // not known (probe 8), so this is chosen.
    void set_speed(int speed);
    int speed() const;

    // The object named so, compared without case, or "#<map ID>". Throws std::runtime_error if
    // none or several match.
    Entity find_object(std::string_view name) const;
    World& world();
    const std::vector<Load>& loads() const;
    const std::vector<Command>& commands() const;
    // The commands the bar shows for a unit, in the order it holds them (session.cpp states the
    // rule). It asks the commands' scripts, whose every effect is undone: asking changes nothing
    // that the simulation, its trace or a capture tells. So for the two below.
    std::vector<Offer> offered(Entity unit);
    // Whether a command takes a click on the target, or on the floor at a point, for the unit.
    bool takes(std::size_t command, Entity unit, const std::variant<Entity, Vec3>& target);
    // The command a right click on the target gives the unit with no icon chosen: of what offered
    // gave for the unit, those possible that take it, the one of the highest priority, the first
    // held among equals. A self-executing one takes a click on its unit alone.
    std::optional<std::size_t> fitting(Entity unit, const std::variant<Entity, Vec3>& target, std::span<const Offer> offers);
    // The IDs and prices of the vehicle units the vehicle browser offers on this map, in the order
    // the unit files are read; call takes the ID.
    std::vector<std::pair<std::string, std::int32_t>> offers() const;
    // What the unit file of a vehicle, or of a person, with this ID offers on this map, or null.
    const content::UnitOffer* offer(std::string_view unit, bool vehicle) const;
    // How many vehicles of the unit are on their way or on the map after a call, and in freeplay how
    // many there are with those at the base, if freeplaybase.xml counts them.
    std::int32_t deployed(std::string_view unit) const;
    std::optional<std::int32_t> based(std::string_view unit) const;
    // What a person's model shows as it moves at a speed, in map units a second (animation_of). A
    // doctor carries an emergency case.
    Animation animation(Entity person, float speed) const;
    // A person's prototype's Gender: 0 man, 1 woman, 2 child, 3 animal.
    std::int32_t gender(Entity person) const;
    // The game strings of the world's roots, which GetGameString and the HUD read.
    const content::GameStrings& strings() const;
    // Host functions run so far, by signature, with how many times.
    const std::map<std::string, std::size_t>& executed() const;
    // The presentation calls of the world loaded, in the order made; an unload empties it.
    const std::vector<Presented>& presented() const;
    // Whether a callback or a load has failed.
    bool failed() const;
    // How the mission ended. Once it has ended, run_until and frame run no tick: the original
    // leaves the map for its mission summary.
    Outcome outcome() const;
    // A mission's score in whole percent once it has succeeded, from the map's scoring table
    // (session.cpp, score_mission); none before and for a failure.
    std::optional<std::int32_t> score() const;

    // The world's state as scripts can observe it, as text: simulated time and the next numbers;
    // entities in spawn order with their components, class, facing, the vehicle a person sits in,
    // seats a script set and a vehicle's occupants, the path each follows and action queues with
    // the points of routes over streets; each area's terrain; who
    // is inside each trigger; timers in start order; commands not yet run; the command and mission
    // parts; and each loaded file's variables. Floats are written as their bits. Handles are written as the spawn number of what they name, so the bytes hold
    // no address, identifier slot, hash order or wall-clock time. For comparing runs and
    // platforms; it is not a save. What a pointer points at is not written, only its element.
    std::string capture() const;

    // The session as it stands between ticks, as the bytes of a save file (game/save.hpp): the
    // world with its entities, components, timers, triggers, level and camera; the collision
    // world; every script variable of every load; the orders and calls pending, freeplay's
    // events, the counts and what the trace was told once; and the map, script files and host
    // types it was made with, by digest. What content gives (navigation, specs, prototypes,
    // units) is read again on resume, and the trace and the presentation calls start empty.
    // Throws std::runtime_error saying what a save would not hold, in a state it cannot
    // (session.cpp, save_refusal).
    std::string save();
    // A session that goes on from a save as the saved one would have: the map loaded from roots
    // and the saved script files loaded again, then what the save holds put back. name is how
    // errors name the save. Throws content::Error naming it if it is damaged, of another version,
    // or made from another map, other script files or another build's types, and as load does.
    static std::unique_ptr<Session> resume(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name, std::string_view bytes,
                                           std::string_view name, jobs::Scheduler* jobs = nullptr);
    // Reads and checks a save as resume does, loading nothing. Throws content::Error.
    static void check_save(std::string_view bytes, std::string_view name);
    // The map a save was made on, to load it for resume. Throws content::Error.
    static std::string saved_map(std::string_view bytes, std::string_view name);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// 64-bit FNV-1a, to compare captures at a glance.
std::uint64_t digest(std::string_view bytes);

// How far apart, in map units, two positions may be and still count as the same when captures
// from two platforms, or from this world and the original, are compared. A person covers 5 units
// a tick; on random moves a start this far off changed 1 to 4 of 1,000 trigger entry or arrival
// ticks, each by one tick. It is also the trace's print precision, and 5 units in the last place
// of a float at the map's edge, 16,384 units out. T07 in plan/TASKS.md gives the measurements.
inline constexpr float position_tolerance = 0.01f;

// Compares two captures: every float or double, written as its bits after "at", "to", "from",
// "via", "speeds", "facing", "float", "double", "life", "health", "drain" or "gain", within
// position_tolerance, and every other byte exactly. Returns nothing if they agree, or the first
// line that differs and why.
std::string compare_captures(std::string_view expected, std::string_view actual);
}
