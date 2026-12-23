#include "play.hpp"
#include "audio/player.hpp"
#include "content/e4m.hpp"
#include "content/files.hpp"
#include "content/fire.hpp"
#include "content/keys.hpp"
#include "content/map.hpp"
#include "game/animate.hpp"
#include "game/collision.hpp"
#include "game/navigation.hpp"
#include "game/save.hpp"
#include "game/session.hpp"
#include "gpu.hpp"
#include "hud.hpp"
#include "hud_buttons.hpp"
#include "imgui.h"
#include "jobs/scheduler.hpp"
#include "loader.hpp"
#include "menu.hpp"
#include "model_view.hpp"
#include "overlay.hpp"
#include "scene/pick.hpp"
#include "video.hpp"
#include "viewer.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace {
using game::Entity;

// How far, in window units, a press may move and still count as a click rather than a drag.
constexpr float click_slop = 4;

std::string in_quotes(std::string_view text) { return "'" + std::string(text) + "'"; }

std::string seconds_text(std::int64_t ms) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", static_cast<double>(ms) / 1000);
    return text;
}

// As many digits as give the float back.
std::string float_text(float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.9g", static_cast<double>(value));
    return text;
}

// The player's camera as a view of the map: its eye, the heading from the eye toward the target
// and how far below the horizon it looks.
game::View view_of(const scene::OrbitCamera& camera) {
    return {.eye = camera.eye(), .yaw = std::remainder(camera.yaw_degrees + 180, 360.0f), .pitch = camera.pitch_degrees, .roll = 0};
}

// A camera that shows a view of the map, looking at where its line of sight meets the ground, or
// at a point as far ahead as the eye is high if it meets none. Roll is not shown.
scene::OrbitCamera orbit_of(const game::View& view, const game::Heights& heights) {
    const float yaw = view.yaw * std::numbers::pi_v<float> / 180, pitch = view.pitch * std::numbers::pi_v<float> / 180;
    const scene::Vec3 ahead{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
    float distance = std::max(std::abs(view.eye[2]), 100.0f);
    if (const std::optional<scene::Vec3> hit = scene::ground_hit({view.eye, ahead}, [&](float x, float y) { return game::ground_height(heights, x, y); }, 50000)) {
        distance = std::max(std::hypot((*hit)[0] - view.eye[0], (*hit)[1] - view.eye[1], (*hit)[2] - view.eye[2]), 1.0f);
    }
    scene::OrbitCamera camera;
    for (int axis = 0; axis < 3; ++axis) camera.target[axis] = view.eye[axis] + ahead[axis] * distance;
    camera.distance = distance;
    camera.yaw_degrees = view.yaw + 180;
    camera.pitch_degrees = view.pitch;
    return camera;
}

// Where the world has an object at a tick, and the way its model's x axis faces seen from above,
// in radians, if it faces any way.
struct Pose {
    scene::Vec3 at{};
    std::optional<float> heading;
};

// What draws an entity.
struct Drawn {
    Entity entity{};
    bool settled = false;  // Its instance is placed, or it has none to draw.
    std::size_t instance = load::none;
    scene::Mat4 placement;     // Its rotation as the map placed it.
    float placed_heading = 0;  // The heading that rotation gives.
    std::uint64_t seen = 0;    // The last frame it was alive.
    game::InHand hand;         // Of a person.
    std::optional<game::Inside> inside;  // Of a person, where it sat in the last frame.
    scene::Mat4 posed;         // As last drawn.
    bool shown = false, posed_once = false;
    // Whether a stretcher team is drawn with its patient on the stretcher, and what draws it the
    // other way, once it has been.
    bool laden = false;
    std::size_t other = load::none;
    bool open = false;  // Of an open house, drawn without its ceiling.
};

constexpr std::uint32_t person_type = 16;  // Of a map's object that is a person.

// A model drawn beside the one that draws an entity, as a flame on it or a tool in its hand.
struct Extra {
    std::size_t instance = load::none;
    std::uint64_t seen = 0;  // The last frame that showed it, 0 once it is hidden.
};
constexpr std::size_t hand_slot = 0, spray_slot = 1, first_flame_slot = 2;

// A door as drawn: how far it stands open, from 0 to 1, and until when something holds it open, in
// the world's seconds.
struct DoorDrawn {
    float open = 0, until = 0;
};
constexpr float door_seconds = 0.5f;  // To open or close: open just as a person gets out (lengths::entered).

// How a door's part is turned while it stands open so far.
scene::Mat4 opened(const load::Part& part, float open) {
    const content::DoorSwing& door = *part.child->door;
    scene::Mat4 turn;
    if (door.type == 1) {
        // A roller shutter goes up from below.
        turn.at(2, 2) = 1 - 0.95f * open;
        turn.at(2, 3) = part.shape.high[2] * (1 - turn.at(2, 2));
        return turn;
    }
    const float length = std::hypot(door.axis[0], door.axis[1], door.axis[2]);
    if (length == 0) return turn;
    const float x = door.axis[0] / length, y = door.axis[1] / length, z = door.axis[2] / length;
    const float angle = door.angle * open * std::numbers::pi_v<float> / 180, c = std::cos(angle), s = std::sin(angle), rest = 1 - c;
    turn.m = {c + x * x * rest,     y * x * rest + z * s, z * x * rest - y * s, 0,
              x * y * rest - z * s, c + y * y * rest,     z * y * rest + x * s, 0,
              x * z * rest + y * s, y * z * rest - x * s, c + z * z * rest,     0,
              0, 0, 0, 1};
    return turn;
}

// What the fire objects of a prototype show while they burn, by their index in game::Fire.
struct Flames {
    struct Point {
        std::vector<content::FireEffect> effects;
        bool grows = false;  // It has effects of both sizes.
        bool own = false;    // The model draws this fire's flame itself.
    };
    std::vector<Point> points;
    // The flames that are children of the prototype, by their parts of the model, with the fire
    // objects each belongs to: mission 01's barrel has one.
    std::vector<std::pair<std::size_t, std::vector<std::size_t>>> children;
};

std::string particles_prototype(const std::string& effect) { return "mod:Prototypes/Objects/Particles/" + effect + ".e4p"; }

// The prototype of a stretcher team with a patient on its stretcher: Data and the mods give it the
// team's name with "injured" after it. No unit or map uses one.
std::string laden_twin(const std::string& prototype) { return prototype.substr(0, prototype.rfind('.')) + "injured.e4p"; }

scene::Mat4 turned(float radians) {
    scene::Mat4 turn;
    turn.at(0, 0) = turn.at(1, 1) = std::cos(radians);
    turn.at(1, 0) = std::sin(radians);
    turn.at(0, 1) = -turn.at(1, 0);
    return turn;
}

scene::Mat4 moved(scene::Vec3 by) {
    scene::Mat4 move;
    for (int axis = 0; axis < 3; ++axis) move.at(axis, 3) = by[axis];
    return move;
}

// At a point, with its x axis toward another.
scene::Mat4 pointed(scene::Vec3 from, scene::Vec3 to) {
    const float x = to[0] - from[0], y = to[1] - from[1], z = to[2] - from[2];
    const float flat = std::hypot(x, y), length = std::max(std::hypot(flat, z), 1e-3f);
    scene::Mat4 pitch;
    pitch.at(0, 0) = pitch.at(2, 2) = flat / length;
    pitch.at(2, 0) = z / length;
    pitch.at(0, 2) = -pitch.at(2, 0);
    return moved(from) * turned(std::atan2(y, x)) * pitch;
}

float heading_of(game::Facing facing) { return std::atan2(facing[1], facing[0]); }

// A synthesized mouse event, as SDL gives one, in window units.
SDL_Event mouse_motion(float x, float y, float xrel, float yrel, SDL_MouseButtonFlags state) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = x;
    event.motion.y = y;
    event.motion.xrel = xrel;
    event.motion.yrel = yrel;
    event.motion.state = state;
    return event;
}

SDL_Event mouse_button(Uint8 button, bool down, float x, float y, Uint8 clicks = 1) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = button;
    event.button.down = down;
    event.button.clicks = clicks;
    event.button.x = x;
    event.button.y = y;
    return event;
}

SDL_Event key_event(SDL_Scancode code, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
    event.key.down = down;
    return event;
}

// The key a name of Specs/keys.xml gives after "Keyboard0.": the names Data's file and Em4.exe's
// own bindings use. "Enter" is taken as the keypad's and "Return" as the main key's (chosen
// without evidence, probe 52).
std::optional<SDL_Scancode> scancode_of(std::string_view name) {
    if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z') return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (name[0] - 'A'));
    if (name.size() == 1 && name[0] >= '1' && name[0] <= '9') return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (name[0] - '1'));
    if (name.size() == 3 && name.starts_with("NP") && name[2] >= '1' && name[2] <= '9') return static_cast<SDL_Scancode>(SDL_SCANCODE_KP_1 + (name[2] - '1'));
    if ((name.size() == 2 || name.size() == 3) && name[0] == 'F' && std::isdigit(static_cast<unsigned char>(name[1]))) {
        const int number = std::atoi(name.data() + 1);
        if (number >= 1 && number <= 12) return static_cast<SDL_Scancode>(SDL_SCANCODE_F1 + (number - 1));
    }
    static constexpr std::pair<std::string_view, SDL_Scancode> others[]{
        {"0", SDL_SCANCODE_0},         {"NP0", SDL_SCANCODE_KP_0},     {"NP+", SDL_SCANCODE_KP_PLUS},  {"NP-", SDL_SCANCODE_KP_MINUS},
        {"PgUp", SDL_SCANCODE_PAGEUP}, {"PgDown", SDL_SCANCODE_PAGEDOWN}, {"Home", SDL_SCANCODE_HOME}, {"Enter", SDL_SCANCODE_KP_ENTER},
        {"Return", SDL_SCANCODE_RETURN}, {"LCtrl", SDL_SCANCODE_LCTRL}, {"RCtrl", SDL_SCANCODE_RCTRL}, {"Space", SDL_SCANCODE_SPACE},
        {"Tab", SDL_SCANCODE_TAB},     {"Escape", SDL_SCANCODE_ESCAPE}};
    for (const auto& [known, code] : others) {
        if (known == name) return code;
    }
    return std::nullopt;
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

// The session, the scene drawn from it and the player's input.
struct Play {
    const PlayOptions& options;
    Gpu& gpu;
    ModelView& view;
    jobs::Scheduler& scheduler;
    jobs::Scheduler& routes;  // The session's route jobs, which a session resumed from the quick save takes.
    game::Session& session;
    const content::E4mMap& map;
    Overlay& overlay;
    UiPainter& painter;
    const game::Heights heights{map.height_columns, map.height_rows, map.heights};
    const std::array<float, 4> ground_bounds = content::read_terrain_layout(options.roots, map).bounds();

    // Loading: the map, then the prototypes of objects the world makes, a load at a time.
    load::Queue queue{decoded_limit};
    std::optional<load::SceneLoad> loader;
    std::vector<SDL_GPUTextureFormat> sampled;
    bool map_loaded = false, bound = false;
    std::size_t objects_placed = 0;
    std::vector<std::size_t> map_instances;  // By map object; load::none where nothing is placed.
    std::map<std::string, std::size_t> models;  // By lower-case prototype, '|' and animation.
    std::vector<std::string> loading, wanted;  // Prototypes of the load running, and of the next.
    std::size_t loading_models = 0;            // Of the load running, applied so far.
    std::set<std::string> asked;               // Keys of models loaded or being loaded.
    std::unordered_map<std::uint32_t, std::size_t> object_of_id;  // Map objects by ID.

    // Drawing the world: what draws each entity, by spawn number; the entity each instance draws,
    // by spawn number; poses at the last two ticks.
    std::vector<Drawn> drawn;
    std::vector<std::uint64_t> owner;
    std::vector<std::uint64_t> bound_spawns;  // Of entities with an instance.
    std::vector<std::optional<Pose>> before, after;
    std::uint64_t frame_number = 0;
    // By the entity's spawn number, the slot of it the model fills, and its prototype.
    std::map<std::tuple<std::uint64_t, std::size_t, std::string>, Extra> extras;
    std::map<std::string, Flames> flames;  // By prototype.
    // Doors not shut, by the vehicle's spawn number and the part of its model, and the time they
    // were last moved.
    std::map<std::pair<std::uint64_t, std::size_t>, DoorDrawn> doors;
    float doors_at = 0;
    std::vector<scene::Vec3> doors_shut;  // The vehicles with a door that fell shut in this frame.

    // The patient on the infobar, who treats it, and since when it shows, in the world's seconds.
    struct Watched {
        Entity patient{}, by{};
        float since = 0;
        bool dead = false;
    };
    std::optional<Watched> watched;

    // The view and input, in window units.
    scene::OrbitCamera camera;
    float width = 1, height = 1;
    // The HUD lays out in the units of the game's dialogs, a screen of 1024 by 768 stretched to the
    // window both ways, as the original draws it at 1600 by 900. Its letters are only as much wider
    // as they are higher.
    static constexpr float hud_width = 1024, hud_height = 768;
    float density = 1;  // Pixels a window unit, without a window as the script sets it.
    // The session's camera as the view last showed it, and the player's view as last sent to the
    // session or taken from it, with the tick boundary it was sent for.
    game::View seen;
    game::View sent;
    std::int64_t sent_due = -1;
    struct Press {
        Uint8 button;
        float x, y;
        bool dragged;
    };
    std::optional<Press> press;
    float mouse_x = 0, mouse_y = 0;
    bool mouse_inside = false;  // It has moved over the window and not left it.
    scene::ScrollSource scroll;
    // Vehicles of a unit to call, all with one crew.
    struct Sending {
        game::Calling calling;
        std::int32_t count = 1;
    };
    // A command chosen in the bar, by its index in Session::commands(), or the vehicles sent with
    // the crew screen's SEND TO, waiting for the right click that gives their target.
    std::optional<std::size_t> aim_command;
    std::optional<Sending> aim_sending;
    // A selection ordered for the next tick boundary, and what it will hold: paused, that is far off.
    bool selecting = false;
    std::vector<Entity> chosen;
    // The command bar, and the units and the tick it was last asked for, with each unit's own offers.
    std::vector<game::Offer> bar;
    std::vector<Entity> bar_units;
    std::vector<std::vector<game::Offer>> bar_offers;
    std::int64_t bar_ms = -1;
    bool equipment_open = false;  // It shows the equipment menu.
    std::string message;  // Why the last order or save was refused.
    std::string replay;  // The `openem4 run` options of every order given.
    // The HUD as last drawn, in its units: its buttons, the last drawn on top, and the dialogs it
    // covers, which clicks do not pass through to the world. The key of the button a left press
    // began on.
    std::vector<HudButton> hud_buttons;
    std::vector<content::UiPlaced> hud_areas;
    std::optional<std::string> hud_down;
    const Department* department = nullptr;  // The one whose units the vehicle browser shows, or null while it is closed.
    std::size_t browser_first = 0;           // The first unit it shows.
    std::optional<Sending> crewing;          // What the crew screen shows, or none while it is closed.
    bool objectives_open = false;            // The objectives window.
    bool minimap_open = true;
    std::array<bool, std::size(minimap_filters)> minimap_shows{true, true, true, true};  // By filter.
    std::optional<MinimapPicture> minimap_picture;  // As last drawn, none while it is closed.
    std::array<std::optional<scene::OrbitCamera>, 3> kept_views;  // By eye button of the minimap. Not saved with the game.
    std::vector<content::UiPlaced> tooltips;  // The HUD's elements that have a tooltip, as last drawn.
    std::deque<content::UiElement> named;     // Those of them that no dialog holds.
    // The campaign mission the player continued into from the success dialog, which play() loads,
    // and whether the session said none follows.
    std::optional<content::CampaignMission> next_up;
    bool no_next = false;
    bool from_menu = false;  // The game was launched with the main menu, which its results lead back to.
    bool to_menu = false;    // The player chose to go back to it.
    // A session resumed from the quick save, with the map it was made on, which play() plays next.
    struct Loaded {
        std::unique_ptr<game::Session> session;
        content::E4mMap map;
        std::string map_name;
    };
    std::optional<Loaded> loaded;
    // The last hint, by name, and when it came; the trace lines looked at for hints.
    std::string hint;
    std::int64_t hint_ms = 0;
    std::size_t trace_seen = 0;
    // What the scripts have done to the HUD, by the presentation calls looked at so far: the
    // supervisor's comments not yet spoken to their end, by name; the tutorial's instruction, a game
    // string, and where it shows; the buttons that blink and those disabled, by key in lower case;
    // and whether the player may open or close the objectives window.
    std::size_t presented_seen = 0;
    std::deque<std::string> comments;
    struct Instruction {
        std::string text;
        std::optional<float> x;
        float y;
    };
    std::optional<Instruction> instruction;
    std::set<std::string> blinking, disabled;
    bool objectives_locked = false;
    bool navigator_shown = true;
    // The first comment's video, the one a texture of the map shows, as the screen in the tutorial's
    // last house does, and the real time played since they were last moved on.
    std::optional<Video> supervisor, screen;
    std::chrono::nanoseconds spoken{};
    // The HUD as last told to the session, and the tick boundary it was told for.
    game::HudState told;
    std::int64_t told_due = -1;
    // The actions of Specs/keys.xml by key, the keys held, and the spawn number of the unit the
    // last jump to a squad unit went to.
    std::map<SDL_Scancode, std::string> key_actions;
    std::set<SDL_Scancode> keys_held;
    std::uint64_t jumped = 0;

    Play(const PlayOptions& options, Gpu& gpu, ModelView& view, jobs::Scheduler& scheduler, jobs::Scheduler& routes, game::Session& session,
         const content::E4mMap& map, Overlay& overlay, UiPainter& painter)
        : options(options), gpu(gpu), view(view), scheduler(scheduler), routes(routes), session(session), map(map), overlay(overlay), painter(painter) {
        for (const SDL_GPUTextureFormat format : {SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM}) {
            if (SDL_GPUTextureSupportsFormat(gpu.device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) sampled.push_back(format);
        }
        map_instances.assign(map.objects.size(), load::none);
        for (std::size_t i = 0; i < map.objects.size(); ++i) object_of_id.emplace(map.objects[i].id, i);
        read_bindings();
        start_load({.prototype = {}, .map = options.map, .roots = options.roots, .animation = {}, .sampled = sampled, .prototypes = {}, .first = {}});
    }
    ~Play() {
        queue.next_world();
        loader.reset();
    }
    Play(const Play&) = delete;
    Play& operator=(const Play&) = delete;

    game::World& world() { return session.world(); }

    void start_load(load::Request request) {
        const std::uint64_t generation = queue.next_world();
        loader.reset();
        loader.emplace(scheduler, std::move(request), queue, generation, ahead_limit);
    }

    bool busy_loading() const { return loader.has_value() || !wanted.empty(); }

    // The share of the map loaded: of its objects placed, 1 only once it is all loaded.
    float progress() const { return map_loaded ? 1 : std::min(static_cast<float>(objects_placed) / static_cast<float>(std::max<std::size_t>(map.objects.size(), 1)), 0.99f); }

    // One frame's share of loading, recorded on commands before anything else.
    void load_step(SDL_GPUCommandBuffer* commands) {
        if (!loader && !wanted.empty()) {
            loading = std::exchange(wanted, {});
            loading_models = 0;
            start_load({.prototype = {}, .map = {}, .roots = options.roots, .animation = {}, .sampled = sampled, .prototypes = loading, .first = view.numbers()});
        }
        if (!loader) return;
        scene::upload_within(queue, upload_budget, [] { return SDL_GetTicksNS(); }, [&](load::Item item) {
            if (auto* place = std::get_if<load::Place>(&item)) {
                const std::size_t object = place->object, model = place->model;
                place->alone = object != load::none && map.objects[object].type == person_type;
                const std::size_t instance = view.apply(std::move(item));
                if (object == load::none) return;
                ++objects_placed;
                map_instances[object] = instance;
                const content::E4mObject& placed = map.objects[object];
                models.try_emplace(game::lower(placed.prototype) + '|' + (placed.animation == "none" ? std::string() : placed.animation), model);
                return;
            }
            if (std::holds_alternative<load::Model>(item) && !loading.empty()) models[game::lower(loading[loading_models++]) + '|'] = view.numbers().models;
            view.apply(std::move(item));
        });
        const ModelView::Uploaded uploaded = view.record_uploads(commands);
        if (!uploaded.finished) return;
        if (!map_loaded) {
            if (!uploaded.error.empty()) throw std::runtime_error(uploaded.error);
            map_loaded = true;
        } else if (!uploaded.error.empty()) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Loading %zu prototypes: %s", loading.size(), uploaded.error.c_str());
        }
        loading.clear();
        loader.reset();
    }

    // Where an entity stands now, and its facing if it has one.
    Pose pose_now(Entity entity) {
        const game::Registry& registry = world().registry;
        Pose pose{.at = registry.get<game::Position>(entity).value, .heading = {}};
        if (const game::Faces* faces = registry.try_get<game::Faces>(entity)) pose.heading = heading_of(faces->value);
        return pose;
    }

    // Each live entity's pose at the tick just run. A person or vehicle without a facing faces the
    // way it last moved: presentation only, chosen without evidence of how the original turns them.
    void snapshot() {
        const game::World& state = world();
        std::swap(before, after);
        before.resize(state.next_spawn);
        after.resize(state.next_spawn);
        for (const Entity entity : state.spawned) {
            const game::Identity& identity = state.registry.get<game::Identity>(entity);
            Pose pose = pose_now(entity);
            const std::optional<Pose>& last = before[identity.spawn];
            if (!pose.heading && last && (identity.kind == game::Kind::person || identity.kind == game::Kind::vehicle)) {
                const float x = pose.at[0] - last->at[0], y = pose.at[1] - last->at[1];
                pose.heading = x * x + y * y > 0.01f ? std::optional(std::atan2(y, x)) : last->heading;
            }
            after[identity.spawn] = pose;
        }
    }

    // Runs the ticks a frame of elapsed time makes due, none past until, taking a pose after each.
    void advance(std::chrono::nanoseconds elapsed, std::int64_t until) {
        game::World& state = world();
        if (!session.paused()) spoken += elapsed;
        for (;;) {
            const std::int64_t before_tick = state.now_ms;
            session.frame(elapsed, std::min(until, state.now_ms + state.step_ms));
            elapsed = {};
            if (state.now_ms == before_tick) break;
            snapshot();
            selecting = false;
        }
        // The tutorial leads straight on to the first mission.
        if (session.tutorial() && session.outcome() == game::Outcome::succeeded && !next_up && !no_next) next_mission();
    }

    void next_mission() {
        next_up = session.next_mission();
        no_next = !next_up;
    }

    // How far the frame is from the last tick to the next: 0 at the last, 1 at the next.
    float between() {
        const double step = static_cast<double>(world().step_ms) * 1e6;
        return static_cast<float>(std::clamp(static_cast<double>(session.owed().count()) / step, 0.0, 1.0));
    }

    // An entity's pose between the last two ticks.
    Pose pose_drawn(Entity entity, std::uint64_t spawn, float t) {
        if (spawn >= after.size() || !after[spawn]) return pose_now(entity);
        const Pose& last = *after[spawn];
        if (!before[spawn]) return last;
        const Pose& first = *before[spawn];
        Pose pose;
        for (int axis = 0; axis < 3; ++axis) pose.at[axis] = first.at[axis] + (last.at[axis] - first.at[axis]) * t;
        pose.heading = last.heading;
        if (first.heading && last.heading) {
            const float turn = std::remainder(*last.heading - *first.heading, 2 * std::numbers::pi_v<float>);
            pose.heading = *first.heading + turn * t;
        }
        return pose;
    }

    // Finds what draws a new entity: the map object it was placed as, or a model of its prototype,
    // which is loaded first if no load has brought it.
    void settle(Drawn& entry, const game::Identity& identity) {
        if (const auto found = object_of_id.find(identity.map_id); found != object_of_id.end()) {
            const content::E4mObject& placed = map.objects[found->second];
            if (game::lower(placed.prototype) == game::lower(identity.prototype)) {
                entry.instance = map_instances[found->second];
                entry.placement = scene::placement({0, 0, 0}, placed.rotation);
                entry.placed_heading = heading_of(game::facing_of(placed.rotation));
                entry.settled = true;
                ask_twin(identity);
                return;
            }
        }
        const std::string key = game::lower(identity.prototype) + '|';
        const auto model = models.find(key);
        if (model == models.end()) {
            if (!identity.prototype.empty() && asked.insert(key).second) wanted.push_back(identity.prototype);
            if (identity.prototype.empty()) entry.settled = true;
            return;
        }
        entry.instance = view.apply(load::Place{.model = model->second, .world_from_model = {}, .ground = false, .object = load::none, .alone = identity.kind == game::Kind::person});
        entry.settled = true;
        ask_twin(identity);
    }

    // Loads the model of a stretcher team with a patient along with the team's own.
    void ask_twin(const game::Identity& identity) {
        if (identity.kind != game::Kind::person) return;
        const std::string twin = laden_twin(identity.prototype);
        if (!asked.insert(game::lower(twin) + '|').second) return;
        if (!content::trace_logical(options.roots, twin).selected.empty()) wanted.push_back(twin);
    }

    // Draws a stretcher team by its other model when it picks someone up or puts them down.
    void load_stretcher(Drawn& entry, const game::Identity& identity) {
        const game::Holding* holding = world().registry.try_get<game::Holding>(entry.entity);
        const bool carries = holding && !holding->arrested;
        if (carries == entry.laden) return;
        if (entry.other == load::none) {
            const auto model = models.find(game::lower(laden_twin(identity.prototype)) + '|');
            if (model == models.end()) return;
            entry.other = view.apply(load::Place{.model = model->second, .world_from_model = {}, .ground = false, .object = load::none, .alone = true});
            if (entry.other == load::none) return;
            own(entry.other, identity.spawn);
        }
        view.pose(entry.instance, entry.posed, false);
        std::swap(entry.instance, entry.other);
        entry.laden = carries;
        entry.posed_once = false;
    }

    void own(std::size_t instance, std::uint64_t spawn) {
        if (owner.size() <= instance) owner.resize(instance + 1, std::numeric_limits<std::uint64_t>::max());
        owner[instance] = spawn;
    }

    // Shows a prototype for this frame in a slot of an entity, once its model has loaded.
    void show(std::uint64_t spawn, std::size_t slot, const std::string& prototype, const scene::Mat4& placed) {
        Extra& extra = extras[{spawn, slot, prototype}];
        if (extra.instance == load::none) {
            const std::string key = game::lower(prototype) + '|';
            const auto model = models.find(key);
            if (model == models.end()) {
                if (asked.insert(key).second) wanted.push_back(prototype);
                return;
            }
            extra.instance = view.apply(load::Place{.model = model->second, .world_from_model = {}, .ground = false, .object = load::none, .alone = false});
            if (extra.instance == load::none) return;
        }
        extra.seen = frame_number;
        view.pose(extra.instance, placed, true);
    }

    // What draws an entity this frame, or null if nothing does.
    const Drawn* shown_as(Entity entity) {
        const std::uint64_t spawn = world().registry.get<game::Identity>(entity).spawn;
        const Drawn* entry = spawn < drawn.size() ? &drawn[spawn] : nullptr;
        return entry && entry->seen == frame_number && entry->instance != load::none && entry->shown ? entry : nullptr;
    }

    const Flames& flames_of(const std::string& prototype, const load::Model& model) {
        const auto [found, added] = flames.try_emplace(prototype);
        Flames& read = found->second;
        if (!added) return read;
        try {
            const content::E4pFile file = content::read_logical(options.roots, prototype, [](std::vector<std::byte> bytes) { return content::read_e4p(bytes); });
            const std::vector<content::FireChild> fires = content::fire_children(file);
            std::vector<std::vector<content::FireEffect>> effects = content::fire_effects(file);
            for (std::size_t i = 0; i < fires.size(); ++i) {
                const auto large = std::ranges::count_if(effects[i], &content::FireEffect::large);
                const bool grows = large > 0 && large < std::ssize(effects[i]);
                read.points.push_back({.effects = std::move(effects[i]), .grows = grows});
            }
        } catch (const content::Error&) {
            return read;  // The session has traced that the prototype's fires cannot be read.
        }
        for (std::size_t part = 0; part < model.parts.size(); ++part) {
            if (!model.parts[part].effect || !model.parts[part].child) continue;
            const std::string reference = game::lower(model.parts[part].child->reference);
            std::vector<std::size_t> belongs;
            for (std::size_t i = 0; i < read.points.size(); ++i) {
                if (!std::ranges::any_of(read.points[i].effects, [&](const content::FireEffect& effect) { return game::lower(particles_prototype(effect.effect)) == reference; })) continue;
                read.points[i].own = true;
                belongs.push_back(i);
            }
            if (!belongs.empty()) read.children.emplace_back(part, std::move(belongs));
        }
        return read;
    }

    // Draws the flames of what burns: a fire object's small effects until it is half as hot as it
    // gets, then its large ones. The editor's manual gives the small ones to a fire's beginning and
    // the large ones to its height; where one takes over is chosen without evidence.
    void draw_flames() {
        const game::World& state = world();
        for (const auto [entity, fire] : state.registry.view<game::Fire>().each()) {
            const Drawn* entry = shown_as(entity);
            if (!entry) continue;
            const game::Identity& identity = state.registry.get<game::Identity>(entity);
            const Flames& known = flames_of(identity.prototype, view.model(entry->instance));
            if (known.points.size() != fire.objects.size()) continue;
            for (const auto& [part, belongs] : known.children) {
                view.pose_part(entry->instance, part, {}, std::ranges::any_of(belongs, [&](std::size_t i) { return fire.objects[i].burning; }));
            }
            std::size_t slot = first_flame_slot;
            for (std::size_t i = 0; i < fire.objects.size(); ++i) {
                const Flames::Point& point = known.points[i];
                const game::FireObject& object = fire.objects[i];
                const std::size_t first = slot;
                slot += point.effects.size();
                if (!object.burning || object.material < 0 || point.own) continue;
                const bool large = 2 * object.temperature >= state.materials[static_cast<std::size_t>(object.material)].max_temperature;
                for (std::size_t e = 0; e < point.effects.size(); ++e) {
                    const content::FireEffect& effect = point.effects[e];
                    if (point.grows && effect.large != large) continue;
                    show(identity.spawn, first + e, particles_prototype(effect.effect),
                         entry->posed * moved(effect.position) * turned(effect.yaw * std::numbers::pi_v<float> / 180));
                }
            }
        }
    }

    // The world's time between the last two ticks as drawn.
    float seconds_drawn() {
        const game::World& state = world();
        return static_cast<float>(static_cast<double>(state.now_ms) / 1000 + between() * static_cast<double>(state.step_ms) / 1000);
    }

    // Holds a vehicle's door of a kind open for some seconds: the one nearest a point, or for one
    // who gets out the one it comes out beside, with those of its group.
    void hold_door(Entity vehicle, game::DoorKind kind, std::optional<game::Vec3> near, float seconds) {
        const Drawn* entry = game::alive(world(), vehicle) ? shown_as(vehicle) : nullptr;
        if (!entry) return;
        const std::int32_t action = kind == game::DoorKind::equipment ? 1 : kind == game::DoorKind::rear ? 3 : 2;
        const game::Vec3 at = near ? *near : game::door_point(world(), vehicle, kind);
        const load::Model& model = view.model(entry->instance);
        const auto is_door = [&](std::size_t part) { return model.parts[part].child && model.parts[part].child->door && model.parts[part].child->door->action == action; };
        std::optional<std::size_t> nearest;
        float best = 0;
        for (std::size_t part = 0; part < model.parts.size(); ++part) {
            if (!is_door(part)) continue;
            const scene::Vec3 hinge = (entry->posed * model.parts[part].model_from_part).transform_point({0, 0, 0});
            const float away = std::hypot(hinge[0] - at[0], hinge[1] - at[1]);
            if (nearest && away >= best) continue;
            nearest = part;
            best = away;
        }
        if (!nearest) return;
        const std::uint64_t spawn = world().registry.get<game::Identity>(vehicle).spawn;
        const std::int32_t group = model.parts[*nearest].child->door->group;
        for (std::size_t part = 0; part < model.parts.size(); ++part) {
            if (part != *nearest && (group == 0 || !is_door(part) || model.parts[part].child->door->group != group)) continue;
            DoorDrawn& door = doors[{spawn, part}];
            door.until = std::max(door.until, seconds_drawn() + seconds);
        }
    }

    // Opens the doors persons get in and out by and take their tools from, and shuts them behind
    // them. How fast is chosen without evidence.
    void draw_doors() {
        const game::Registry& registry = world().registry;
        for (const auto [entity, actions] : registry.view<game::Actions>().each()) {
            if (actions.queue.empty() || !actions.queue.front().started || !registry.all_of<game::Traits>(entity)) continue;
            const game::Action& action = actions.queue.front();
            const game::Inside* inside = registry.try_get<game::Inside>(entity);
            if (action.type == game::Action::Type::leave && inside) {
                hold_door(inside->vehicle, inside->transport || inside->squad ? game::DoorKind::rear : game::DoorKind::passenger, {}, 0);
            } else if (action.type == game::Action::Type::enter || action.type == game::Action::Type::equip) {
                hold_door(action.object, action.type == game::Action::Type::enter ? game::DoorKind::passenger : game::DoorKind::equipment, registry.get<game::Position>(entity).value, 0);
            }
        }
        // One whose seat changes without an action of its own, as a patient put into an ambulance.
        for (const Entity entity : world().spawned) {
            if (!registry.all_of<game::Traits>(entity)) continue;
            Drawn& entry = drawn[registry.get<game::Identity>(entity).spawn];
            const game::Inside* inside = registry.try_get<game::Inside>(entity);
            const std::optional<game::Inside> now = inside ? std::optional(*inside) : std::nullopt;
            const std::optional<game::Inside> last = std::exchange(entry.inside, now);
            if (!bound || now.has_value() == last.has_value()) continue;
            const game::Inside& seat = now ? *now : *last;
            hold_door(seat.vehicle, seat.transport || seat.squad ? game::DoorKind::rear : game::DoorKind::passenger, {}, door_seconds);
        }
        const float now = seconds_drawn(), step = std::max(now - doors_at, 0.0f) / door_seconds;
        doors_at = now;
        std::set<std::uint64_t> shut;
        std::erase_if(doors, [&](auto& drawn_door) {
            auto& [of, door] = drawn_door;
            const Drawn& entry = drawn[of.first];
            if (entry.seen != frame_number || entry.instance == load::none) return true;
            door.open = std::clamp(door.open + (now <= door.until ? step : -step), 0.0f, 1.0f);
            const load::Part& part = view.model(entry.instance).parts[of.second];
            view.pose_part(entry.instance, of.second, opened(part, door.open), true);
            if (door.open > 0 || now <= door.until) return false;
            if (part.child->door->type != 1) shut.insert(of.first);
            return true;
        });
        doors_shut.clear();
        for (const std::uint64_t spawn : shut) doors_shut.push_back(drawn[spawn].posed.transform_point({0, 0, 0}));
    }

    // Leaves the ceiling off the open houses that show what is inside.
    void draw_ceilings() {
        for (const std::uint64_t spawn : bound_spawns) {
            Drawn& entry = drawn[spawn];
            if (entry.seen != frame_number || world().registry.get<game::Identity>(entry.entity).kind != game::Kind::open_house) continue;
            const bool open = game::ceiling_open(world(), entry.entity);
            if (open == entry.open) continue;
            entry.open = open;
            const load::Model& model = view.model(entry.instance);
            for (std::size_t part = 0; part < model.parts.size(); ++part) {
                if (model.parts[part].child && model.parts[part].child->group == "Ceiling") view.pose_part(entry.instance, part, {}, !open);
            }
        }
    }

    // Follows the patient the first unit selected treats. One that dies meanwhile stays, dead, until
    // the unit has something else to do.
    void watch_patient() {
        const game::Registry& registry = world().registry;
        const std::vector<Entity> units = selected();
        const game::Actions* actions = units.empty() ? nullptr : registry.try_get<game::Actions>(units.front());
        const game::Action* action = actions && !actions->queue.empty() ? &actions->queue.front() : nullptr;
        if (action && action->type == game::Action::Type::heal && action->started && game::alive(world(), action->object)) {
            if (!watched || watched->patient != action->object || watched->by != units.front()) watched = {.patient = action->object, .by = units.front(), .since = seconds_drawn()};
            return;
        }
        if (watched && (action || units.empty() || units.front() != watched->by || !game::alive(world(), watched->patient))) watched.reset();
        if (!watched) return;
        watched->dead = registry.get<game::Traits>(watched->patient).dead;
        if (!watched->dead) watched.reset();
    }

    // Draws what persons have in the hand, where it was as last drawn: a frame behind the body.
    void draw_hands() {
        for (const std::uint64_t spawn : bound_spawns) {
            const Drawn& entry = drawn[spawn];
            const game::InHand& hand = entry.hand;
            if (hand.equipment.empty() || entry.seen != frame_number || !entry.shown) continue;
            scene::Mat4 lies;
            if (hand.lie != game::InHand::Lie::ground) {
                const std::optional<scene::Mat4> bone = view.bone(entry.instance, "hand_r");
                if (!bone) continue;
                if (hand.lie == game::InHand::Lie::turned) lies = turned(std::numbers::pi_v<float>);
                // The fingers of a hand that hangs down point along the bone's x axis, and its z axis forward.
                if (hand.lie == game::InHand::Lie::hanging) lies.m = {0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1};
                lies = *bone * lies;
            }
            show(spawn, hand_slot, "mod:Prototypes/Objects/Equipment/" + std::string(hand.equipment) + ".e4p", entry.posed * lies * moved(hand.by));
        }
    }

    // Draws what is sprayed on fires: from a person's hand, or a vehicle's cannon, which turns to
    // it, to the nearest point of the target that burns.
    void draw_sprays() {
        const game::World& state = world();
        for (const auto [entity, actions] : state.registry.view<game::Actions>().each()) {
            if (actions.queue.empty()) continue;
            const game::Action& action = actions.queue.front();
            if (!action.started || (action.type != game::Action::Type::extinguish && action.type != game::Action::Type::cool)) continue;
            const Drawn* entry = shown_as(entity);
            if (!entry || !game::alive(state, action.object)) continue;
            std::optional<scene::Vec3> from;
            std::optional<std::size_t> cannon;
            const game::Traits* traits = state.registry.try_get<game::Traits>(entity);
            if (traits) {
                if (const std::optional<scene::Mat4> hand = view.bone(entry->instance, "hand_r")) from = (entry->posed * *hand).transform_point({0, 0, 0});
            } else {
                const load::Model& model = view.model(entry->instance);
                for (std::size_t part = 0; !cannon && part < model.parts.size(); ++part) {
                    if (model.parts[part].child && model.parts[part].child->name == "cannon") cannon = part;
                }
                if (cannon) from = (entry->posed * model.parts[*cannon].model_from_part).transform_point({0, 0, 0});
            }
            if (!from) continue;
            scene::Vec3 to = state.registry.get<game::Position>(action.object).value;
            std::pair<bool, float> best{false, std::numeric_limits<float>::infinity()};  // Whether it burns, and how far off it is.
            const game::Fire* fire = state.registry.try_get<game::Fire>(action.object);
            for (std::uint32_t i = 0; fire && i < fire->objects.size(); ++i) {
                const scene::Vec3 at = game::fire_place(state, {action.object, i, false});
                const std::pair<bool, float> found{fire->objects[i].burning, std::hypot(at[0] - (*from)[0], at[1] - (*from)[1], at[2] - (*from)[2])};
                if (found.first < best.first || (found.first == best.first && found.second >= best.second)) continue;
                best = found;
                to = at;
            }
            if (cannon) {
                const float heading = std::atan2(entry->posed.at(1, 0), entry->posed.at(0, 0));
                view.pose_part(entry->instance, *cannon, turned(std::atan2(to[1] - (*from)[1], to[0] - (*from)[0]) - heading), true);
            }
            show(state.registry.get<game::Identity>(entity).spawn, spray_slot,
                 particles_prototype(traits && traits->tool == game::Tool::extinguisher ? "useextinguish" : "waterjet01"), pointed(*from, to));
        }
    }

    // How fast an entity moved over the last tick, in map units a second. One a script set
    // elsewhere did not walk there.
    float pace(std::uint64_t spawn) {
        if (spawn >= after.size() || !after[spawn] || !before[spawn]) return 0;
        const scene::Vec3 &from = before[spawn]->at, &to = after[spawn]->at;
        const float speed = std::hypot(to[0] - from[0], to[1] - from[1]) * 1000 / static_cast<float>(world().step_ms);
        return speed < 600 ? speed : 0;
    }

    // Poses every live entity's instance as the world has it, between the last two ticks; hides
    // those of entities gone, hidden or inside a vehicle.
    void sync() {
        game::World& state = world();
        ++frame_number;
        const float t = between();
        if (drawn.size() < state.next_spawn) drawn.resize(state.next_spawn);
        for (const Entity entity : state.spawned) {
            const game::Identity& identity = state.registry.get<game::Identity>(entity);
            if (identity.kind == game::Kind::floor) continue;
            Drawn& entry = drawn[identity.spawn];
            entry.entity = entity;
            entry.seen = frame_number;
            if (!entry.settled) {
                settle(entry, identity);
                if (entry.instance != load::none) {
                    own(entry.instance, identity.spawn);
                    bound_spawns.push_back(identity.spawn);
                }
            }
            if (entry.instance == load::none) continue;
            // A person carried goes as the one who carries it, on its stretcher or over its shoulder.
            const game::Held* held = state.registry.try_get<game::Held>(entity);
            const Entity by = held && !held->arrested ? held->by : entity;
            const std::uint64_t by_spawn = state.registry.get<game::Identity>(by).spawn;
            if (identity.kind == game::Kind::person) {
                load_stretcher(entry, identity);
                const game::Animation animation = session.animation(entity, pace(by_spawn));
                view.play(entry.instance, animation.names, animation.speed, animation.take, !bound);
                entry.hand = animation.hand;
            }
            std::uint32_t lights = 0;
            if (const auto* on = state.registry.try_get<game::Lights>(entity)) {
                if (on->blue) lights |= 1u << static_cast<unsigned>(content::LightType::blue);
                if (on->special) lights |= 1u << static_cast<unsigned>(content::LightType::special);
            }
            view.set_lights(entry.instance, lights);
            Pose pose = pose_drawn(by, by_spawn, t);
            if (by != entity) {
                pose.heading = pose.heading.value_or(drawn[by_spawn].placed_heading);
                pose.at[0] += std::cos(*pose.heading) * game::shoulder_offset;
                pose.at[1] += std::sin(*pose.heading) * game::shoulder_offset;
            }
            scene::Mat4 placed = entry.placement;
            if (pose.heading) placed = turned(*pose.heading - entry.placed_heading) * placed;
            for (int axis = 0; axis < 3; ++axis) placed.at(axis, 3) = pose.at[axis];
            const bool on_stretcher = by != entity && drawn[by_spawn].laden;
            const bool shown = !state.registry.all_of<game::Hidden>(entity) && !state.registry.all_of<game::Inside>(entity) && !on_stretcher;
            if (entry.posed_once && shown == entry.shown && placed.m == entry.posed.m) continue;
            view.pose(entry.instance, placed, shown);
            entry.posed = placed;
            entry.shown = shown;
            entry.posed_once = true;
        }
        draw_ceilings();
        draw_doors();
        watch_patient();
        draw_flames();
        draw_hands();
        draw_sprays();
        for (auto& [of, extra] : extras) {
            if (extra.seen == 0 || extra.seen == frame_number) continue;
            view.pose(extra.instance, {}, false);
            extra.seen = 0;
        }
        std::erase_if(bound_spawns, [&](std::uint64_t spawn) {
            Drawn& entry = drawn[spawn];
            if (entry.seen == frame_number) return false;
            view.pose(entry.instance, entry.posed, false);
            owner[entry.instance] = std::numeric_limits<std::uint64_t>::max();
            entry.instance = load::none;
            return true;
        });
        if (bound) return;
        // Map objects no live entity stands for, as ones the mission's Start deleted, are not drawn.
        bound = true;
        for (std::size_t i = 0; i < map.objects.size(); ++i) {
            const std::size_t instance = map_instances[i];
            if (instance == load::none || (instance < owner.size() && owner[instance] != std::numeric_limits<std::uint64_t>::max())) continue;
            view.pose(instance, scene::placement(map.objects[i].position, map.objects[i].rotation), false);
        }
    }

    // The objects under a point of the view, those with a part the point's ray enters, the smallest
    // first. A person carried counts for the one who carries it: it covers half of it, and no
    // command of Data takes a person carried but UnloadPerson, which takes either.
    std::vector<Entity> entities_at(float x, float y) {
        const scene::Ray ray = scene::pixel_ray(camera, width, height, x, y);
        std::vector<Entity> entities;
        std::vector<scene::Box> boxes;
        for (const std::size_t instance : view.pick(ray)) {
            if (instance >= owner.size() || owner[instance] == std::numeric_limits<std::uint64_t>::max()) continue;
            const Entity entity = drawn[owner[instance]].entity;
            if (!game::alive(world(), entity)) continue;
            const game::Held* held = world().registry.try_get<game::Held>(entity);
            entities.push_back(held && !held->arrested ? held->by : entity);
            boxes.push_back(view.bounds(instance));
        }
        std::vector<Entity> found;
        for (const std::size_t i : scene::smallest_first(ray, boxes)) {
            if (!std::ranges::contains(found, entities[i])) found.push_back(entities[i]);
        }
        return found;
    }

    // What a left click there selects: of the units under it a person before a vehicle, whatever
    // else is in the way.
    std::optional<Entity> unit_at(float x, float y) {
        std::vector<Entity> units = entities_at(x, y);
        std::erase_if(units, [&](Entity entity) { return !game::select_refusal(world(), entity).empty(); });
        const auto person = std::ranges::find(units, game::Kind::person, [&](Entity entity) { return world().registry.get<game::Identity>(entity).kind; });
        if (person != units.end()) return *person;
        return units.empty() ? std::nullopt : std::optional(units.front());
    }

    std::optional<scene::Vec3> ground_at(float x, float y) {
        return scene::ground_hit(scene::pixel_ray(camera, width, height, x, y), [&](float gx, float gy) { return game::ground_height(heights, gx, gy); },
                                 camera.distance * 20);
    }

    std::string name_of(Entity entity) { return "#" + std::to_string(world().registry.get<game::Identity>(entity).map_id); }

    // Gives an order for the next tick boundary, which the window's clicks fall on, as the
    // simulation next runs there: when the original applies a click within its step is not
    // known. Logged as the `openem4 run` option that gives it; a refusal is shown in the infobar.
    // One may wait longer.
    template <typename Give>
    void order(const std::string& option, Give&& give, std::int64_t wait_ms = 0) {
        const game::World& state = world();
        const std::int64_t due = state.now_ms + state.step_ms + wait_ms;
        const std::size_t space = std::min(option.find(' '), option.size());
        const std::string text = option.substr(0, space) + " " + seconds_text(due) + option.substr(space);
        try {
            give(due);
        } catch (const std::exception& error) {
            message = error.what();
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s refused: %s", text.c_str(), error.what());
            return;
        }
        message.clear();
        replay += " " + text;
        SDL_Log("Order %s", text.c_str());
    }

    void select(const std::vector<Entity>& units) {
        std::vector<std::string> names;
        std::string list;
        for (const Entity unit : units) {
            names.push_back(name_of(unit));
            list += (list.empty() ? "" : ",") + names.back();
        }
        order("--select " + in_quotes(names.empty() ? "none" : list), [&](std::int64_t due) { session.select(names, due); });
        selecting = true;
        chosen = units;
        aim_command.reset();
        aim_sending.reset();
        equipment_open = false;
    }

    // The units selected, as the clicks so far leave them.
    std::vector<Entity> selected() {
        std::vector<Entity> units = selecting ? chosen : world().selection;
        std::erase_if(units, [&](Entity unit) { return !game::alive(world(), unit); });
        return units;
    }

    // Asks for the command bar again once a tick or a click has passed: for several units, every
    // command one of them is offered, possible if it is for any of them (chosen without evidence).
    void refresh_bar() {
        const std::vector<Entity> units = selected();
        if (units == bar_units && world().now_ms == bar_ms) return;
        bar.clear();
        bar_offers.clear();
        for (const Entity unit : units) {
            for (const game::Offer& offer : bar_offers.emplace_back(session.offered(unit))) {
                const auto shown = std::ranges::find(bar, offer.command, &game::Offer::command);
                if (shown == bar.end()) bar.push_back(offer);
                else shown->possible = shown->possible || offer.possible;
            }
        }
        bar_units = units;
        bar_ms = world().now_ms;
        if (aim_command && !offered(*aim_command)) aim_command.reset();
    }

    // Whether the bar shows a command as possible.
    bool offered(std::size_t command) const {
        return std::ranges::any_of(bar, [&](const game::Offer& offer) { return offer.command == command && offer.possible; });
    }

    using Target = std::variant<Entity, scene::Vec3>;

    // Gives a command to units: one order for the whole selection, else one for each unit.
    void issue(std::size_t command, const std::vector<Entity>& units, const Target& target) {
        const std::string name = session.commands()[command].name;
        std::vector<std::string> callers;
        for (const Entity unit : units) callers.push_back(name_of(unit));
        if (units == selected()) callers = {"selection"};
        for (const std::string& caller : callers) {
            const std::string option = "--issue " + in_quotes(name) + " " + in_quotes(caller) + " ";
            if (const scene::Vec3* point = std::get_if<scene::Vec3>(&target)) {
                order(option + float_text((*point)[0]) + " " + float_text((*point)[1]), [&](std::int64_t due) { session.issue(name, caller, (*point)[0], (*point)[1], due); });
            } else {
                const std::string on = name_of(std::get<Entity>(target));
                order(option + in_quotes(on), [&](std::int64_t due) { session.issue(name, caller, on, due); });
            }
        }
    }

    // A command's icon clicked. One that executes itself, as EmptyCar, is given at once, each unit
    // its own target. Another waits for the right click on its target; a second click on its icon
    // takes it back. A piece of equipment is fetched from the nearest vehicle that has it, as the
    // game's help says (POI_RW_01, M02_HELP_GTF_GETOUT), and waits too, for a right click on another
    // vehicle: mission 1's hints have the player click the truck (M01_STATE_5A).
    void choose(std::size_t command) {
        if (!offered(command)) return;
        const std::vector<Entity> units = selected();
        // One that takes the unit itself as its target needs no other: the tutorial says of the icons of
        // RemoveFirehose (TUT21) and UnloadPerson (TUT33) that a click on them is enough.
        const bool self_executes = session.commands()[command].self_executes();
        bool given = false;
        for (const Entity unit : units) {
            const std::vector<game::Offer> offers = session.offered(unit);
            if (std::ranges::none_of(offers, [&](const game::Offer& offer) { return offer.command == command && offer.possible; })) continue;
            if (!self_executes && !session.takes(command, unit, unit)) continue;
            issue(command, {unit}, unit);
            given = true;
        }
        if (self_executes || given) return;
        aim_sending.reset();
        aim_command = aim_command == command ? std::nullopt : std::optional(command);
        if (!aim_command || !fetches(command)) return;
        for (const Entity unit : units) {
            const game::Registry& registry = world().registry;
            const scene::Vec3 from = registry.get<game::Position>(unit).value;
            std::optional<std::pair<float, Entity>> nearest;
            for (const Entity entity : world().spawned) {
                if (registry.get<game::Identity>(entity).kind != game::Kind::vehicle || !session.takes(command, unit, entity)) continue;
                const scene::Vec3 at = registry.get<game::Position>(entity).value;
                const float distance = std::hypot(at[0] - from[0], at[1] - from[1]);
                if (!nearest || distance < nearest->first) nearest = {distance, entity};
            }
            if (nearest) issue(command, {unit}, nearest->second);
        }
        equipment_open = false;
    }

    // Whether a command is one of the equipment menu's.
    bool fetches(std::size_t command) const {
        return std::ranges::any_of(bar, [&](const game::Offer& offer) { return offer.command == command && offer.equipment; });
    }

    // A left click selects what is under it, and on what cannot be selected, or on the ground, empties
    // the selection, as the tutorial has the player do (TUT43). A second click at once on a unit gives
    // it the command its own right click would, if that takes a double click (SetDoubleClickable).
    void left_click(float x, float y, int clicks) {
        aim_sending.reset();
        const std::optional<Entity> picked = unit_at(x, y);
        if (clicks == 2 && picked && std::ranges::contains(selected(), *picked)) {
            const std::optional<std::size_t> command = command_for(std::nullopt, *picked, *picked);
            if (command && session.commands()[*command].double_clickable) issue(*command, {*picked}, *picked);
            return;
        }
        if (picked) select({*picked});
        else if (!selected().empty()) select({});
    }

    // The persons of a unit's default crew, by ID.
    std::vector<std::string> default_crew(std::string_view unit) const {
        std::vector<std::string> crew;
        if (const content::UnitOffer* offer = session.offer(unit, true)) {
            for (const auto& [id, count] : offer->crew) crew.insert(crew.end(), static_cast<std::size_t>(std::max(count, 0)), id);
        }
        return crew;
    }

    // What the vehicles cost with their crews.
    std::int64_t cost_of(const Sending& sending) const {
        const content::UnitOffer* vehicle = session.offer(sending.calling.unit, true);
        std::int64_t cost = vehicle ? vehicle->price : 0;
        for (const std::string& id : *sending.calling.crew) {
            if (const content::UnitOffer* person = session.offer(id, false)) cost += person->price;
        }
        return cost * sending.count;
    }

    // Whether the money, and in freeplay the base, allows that many vehicles.
    bool affordable(const Sending& sending) {
        const std::string& unit = sending.calling.unit;
        const std::optional<std::int32_t> based = session.based(unit);
        return cost_of(sending) <= world().money && (!based || session.deployed(unit) + sending.count <= *based);
    }

    // Calls the vehicles, each with an order of its own, 2 s after the one before and to a place
    // 500 units beside its, since vehicles drive and stand in each other (chosen without evidence).
    void send(const Sending& sending) {
        game::Calling calling = sending.calling;
        std::string crew;
        for (const std::string& id : *calling.crew) crew += (crew.empty() ? "" : ",") + id;
        const std::string crewed = *calling.crew == default_crew(calling.unit) ? "" : " --crew " + in_quotes(crew.empty() ? "none" : crew);
        for (std::int32_t i = 0; i < sending.count; ++i) {
            const std::string place = calling.to ? float_text((*calling.to)[0]) + " " + float_text((*calling.to)[1]) : "meeting-point";
            order("--call " + in_quotes(calling.unit) + " " + place + crewed, [&](std::int64_t due) { session.call(calling, due); }, i * 2000);
            if (calling.to) (*calling.to)[0] += 500;
        }
    }

    // What a right click at a point of the window may be for: each object there, the smallest first,
    // then the ground behind them, unless a person or vehicle is there.
    std::vector<Target> targets_at(float x, float y) {
        std::vector<Target> targets;
        bool stands = false;
        for (const Entity picked : entities_at(x, y)) {
            const game::Kind kind = world().registry.get<game::Identity>(picked).kind;
            stands = stands || kind == game::Kind::person || kind == game::Kind::vehicle;
            targets.emplace_back(picked);
        }
        if (const std::optional<scene::Vec3> ground = stands ? std::nullopt : ground_at(x, y)) targets.emplace_back(*ground);
        return targets;
    }

    // The command a right click on a target gives a selected unit: the one chosen in the bar if it
    // takes the target, or with none chosen the one that fits it.
    std::optional<std::size_t> command_for(std::optional<std::size_t> chosen_command, Entity unit, const Target& target) {
        if (chosen_command) return session.takes(*chosen_command, unit, target) ? chosen_command : std::nullopt;
        refresh_bar();
        return session.fitting(unit, target, bar_offers.at(static_cast<std::size_t>(std::ranges::find(bar_units, unit) - bar_units.begin())));
    }

    // A right click gives an order. The vehicles sent with SEND TO are called to the ground there. The
    // command chosen in the bar goes to the units that can give it to what was clicked, and stays
    // chosen if none can. With none chosen, each unit gets the command that fits what was clicked.
    // On anything but a person or vehicle that no command takes, the click counts for the ground
    // behind it (chosen without evidence).
    void right_click(float x, float y) {
        // With Ctrl held, the person or vehicle clicked joins the selection: the tutorial's TUT41
        // has the player "hold the Ctrl key on your keyboard and right-click on the sniper" to
        // select it beside the marksman.
        if (keys_held.contains(SDL_SCANCODE_LCTRL) || keys_held.contains(SDL_SCANCODE_RCTRL)) {
            const std::optional<Entity> picked = unit_at(x, y);
            if (!picked) return;
            std::vector<Entity> units = selected();
            if (!std::ranges::contains(units, *picked)) units.push_back(*picked);
            select(units);
            return;
        }
        if (aim_sending) {
            const std::optional<scene::Vec3> ground = ground_at(x, y);
            if (!ground || !session.sends_to((*ground)[0], (*ground)[1])) return;
            aim_sending->calling.to = {(*ground)[0], (*ground)[1]};
            send(*std::exchange(aim_sending, {}));
            return;
        }
        const std::vector<Target> targets = targets_at(x, y);
        const std::vector<Entity> units = selected();
        // The first target a command takes, given to every unit that has one for it.
        const auto give = [&](std::optional<std::size_t> chosen_command) {
            for (const Target& target : targets) {
                std::map<std::size_t, std::vector<Entity>> orders;
                for (const Entity unit : units) {
                    if (const std::optional<std::size_t> command = command_for(chosen_command, unit, target)) orders[*command].push_back(unit);
                }
                for (const auto& [command, callers] : orders) issue(command, callers, target);
                if (!orders.empty()) return true;
            }
            return false;
        };
        if (aim_command) {
            const std::size_t command = *aim_command;
            const bool given = give(command);
            if (given && !session.commands()[command].stays_current) aim_command.reset();
            if (given || !fetches(command)) return;
            aim_command.reset();  // The equipment is on its way already.
        }
        give(std::nullopt);
    }

    // The name of the pointer's picture: over the world the cursor of the command a right click would
    // give there, the first selected unit's that has one, as a picture of the original shows Move's
    // with an ambulance selected. Where a command chosen in the bar cannot be given it is the plain
    // arrow (chosen without evidence).
    std::string pointer_name() {
        if (over_hud(mouse_x, mouse_y) || (press && press->dragged)) return "default";
        if (aim_sending) return "sendto";
        const std::vector<Entity> units = selected();
        if (units.empty()) return "default";
        const std::vector<Target> targets = targets_at(mouse_x, mouse_y);
        const auto cursor = [&](std::optional<std::size_t> chosen_command) -> std::optional<std::string> {
            for (const Target& target : targets) {
                for (const Entity unit : units) {
                    const std::optional<std::size_t> found = command_for(chosen_command, unit, target);
                    if (!found) continue;
                    const game::Command& command = session.commands()[*found];
                    return command.cursor.empty() ? command.name : command.cursor;
                }
            }
            return std::nullopt;
        };
        std::optional<std::string> name = cursor(aim_command);
        if (!name && aim_command && fetches(*aim_command)) name = cursor(std::nullopt);
        return name.value_or("default");
    }

    // The game's pointer in place of the system's, one pixel of its picture a unit of the window as
    // the original's, its tip at the picture's corner.
    void pointer(ImDrawList& list) {
        if (!mouse_inside || ImGui::GetIO().WantCaptureMouse) return;
        const UiPainter::Image* image = painter.image("mod:UI/Game/Icons/Cursor/" + pointer_name() + ".dds");
        if (!image) image = painter.image("mod:UI/Game/Icons/Cursor/missing.dds");
        if (!image) return;
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        const float x = std::floor(mouse_x), y = std::floor(mouse_y);
        UiPainter::draw_image(list, *image, {x, y}, {x + image->width, y + image->height});
    }

    // Where an entity's origin shows, as drawn.
    std::optional<std::array<float, 2>> shown_at(Entity entity) {
        const Drawn& entry = drawn[world().registry.get<game::Identity>(entity).spawn];
        if (entry.instance == load::none || !entry.shown) return std::nullopt;
        return scene::pixel_of(camera, width, height, {entry.posed.at(0, 3), entry.posed.at(1, 3), entry.posed.at(2, 3)});
    }

    // A left drag selects the persons and vehicles that may be selected whose origins show inside
    // its frame, in spawn order (chosen without evidence of what the original's frame takes in).
    void frame_select(float x0, float y0, float x1, float y1) {
        std::vector<Entity> units;
        for (const Entity entity : world().spawned) {
            const game::Kind kind = world().registry.get<game::Identity>(entity).kind;
            if ((kind != game::Kind::person && kind != game::Kind::vehicle) || !game::select_refusal(world(), entity).empty()) continue;
            const std::optional<std::array<float, 2>> at = shown_at(entity);
            if (at && (*at)[0] >= std::min(x0, x1) && (*at)[0] <= std::max(x0, x1) && (*at)[1] >= std::min(y0, y1) && (*at)[1] <= std::max(y0, y1)) {
                units.push_back(entity);
            }
        }
        if (!units.empty() || !selected().empty()) select(units);
    }

    void handle(const SDL_Event& event) {
        const bool taken = overlay.take(event);
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            mouse_x = event.motion.x;
            mouse_y = event.motion.y;
            mouse_inside = true;
        } else if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
            mouse_inside = false;
        }
        if (event.type == SDL_EVENT_KEY_UP) keys_held.erase(event.key.scancode);
        if (taken) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) press.reset();
            return;
        }
        if (event.type == SDL_EVENT_KEY_DOWN) {
            keys_held.insert(event.key.scancode);
            if (!event.key.repeat) key_pressed(event.key.scancode);
            return;
        }
        // A press on the HUD stays there: a click on a button presses it when released on it, a left
        // one or, on the minimap's eye buttons, a right one. On the minimap itself the view follows
        // the mouse while it is held.
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !press && !hud_down && over_hud(event.button.x, event.button.y)) {
            const HudButton* on = hud_button(event.button.x, event.button.y);
            const bool takes = on && (event.button.button == SDL_BUTTON_LEFT || (event.button.button == SDL_BUTTON_RIGHT && on->key.starts_with("view ")));
            hud_down = takes ? on->key : std::string();
            if (hud_down == "map") look_from_map(event.button.x, event.button.y);
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_MOTION && hud_down == "map") {
            look_from_map(event.motion.x, event.motion.y);
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && hud_down) {
            const HudButton* on = hud_button(event.button.x, event.button.y);
            if (on && on->key == *hud_down) {
                if (event.button.button == SDL_BUTTON_LEFT) press_button(on->key);
                else if (event.button.button == SDL_BUTTON_RIGHT && on->key.starts_with("view ")) kept_view(on->key).reset();
            }
            hud_down.reset();
            return;
        }
        // What the scripts let the player do to the view (Camera::Enable... and Disable...).
        const game::SceneCamera& held = world().level.camera;
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !press) {
            press = Press{.button = event.button.button, .x = event.button.x, .y = event.button.y, .dragged = false};
        } else if (event.type == SDL_EVENT_MOUSE_MOTION && press) {
            if (std::hypot(event.motion.x - press->x, event.motion.y - press->y) > click_slop) press->dragged = true;
            if (press->button == SDL_BUTTON_MIDDLE && held.rotates) {
                camera.orbit(-event.motion.xrel * 0.4f, 0);
                tilt_to(camera.pitch_degrees + event.motion.yrel * 0.4f);
            }
            if (press->button == SDL_BUTTON_RIGHT && press->dragged && held.moves) camera.pan(event.motion.xrel, event.motion.yrel, height);
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && press && event.button.button == press->button) {
            const Press released = *press;
            press.reset();
            if (released.button == SDL_BUTTON_LEFT && released.dragged) frame_select(released.x, released.y, event.button.x, event.button.y);
            else if (released.button == SDL_BUTTON_LEFT) left_click(event.button.x, event.button.y, event.button.clicks);
            else if (released.button == SDL_BUTTON_RIGHT && !released.dragged) right_click(event.button.x, event.button.y);
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL && scroll.from_trackpad(event.wheel.x, event.wheel.y, event.wheel.timestamp)) {
            // As the viewer: the ground follows two fingers, and with Alt held the view orbits.
            if (SDL_GetModState() & SDL_KMOD_ALT) {
                if (held.rotates) {
                    camera.orbit(event.wheel.x * 4, 0);
                    tilt_to(camera.pitch_degrees + event.wheel.y * 4);
                }
            } else if (held.moves) {
                camera.pan(-event.wheel.x * 10, event.wheel.y * 10, height);
            }
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.y != 0 && held.zooms) {
            zoom_to(camera.distance * std::pow(0.9f, event.wheel.y));
        } else if (event.type == SDL_EVENT_PINCH_UPDATE && event.pinch.scale > 0 && held.zooms) {
            zoom_to(camera.distance / event.pinch.scale);
        }
    }

    // A point of the window in the HUD's units.
    std::array<float, 2> in_hud(float x, float y) const { return {x * hud_width / width, y * hud_height / height}; }

    bool over_hud(float x, float y) const {
        const std::array<float, 2> at = in_hud(x, y);
        return std::ranges::any_of(hud_areas, [&](const content::UiPlaced& area) { return area.contains(at[0], at[1]); });
    }

    // The HUD's button at a point of the window, or null.
    const HudButton* hud_button(float x, float y) const {
        const std::array<float, 2> at = in_hud(x, y);
        return button_at(hud_buttons, at[0], at[1]);
    }

    // Centres the view on the ground the minimap shows at a point of the window.
    void look_from_map(float x, float y) {
        if (!minimap_picture || camera_held() || !world().level.camera.moves) return;
        const std::array<float, 2> at = in_hud(x, y), ground = minimap_picture->ground_at(at[0], at[1]);
        camera.target = {ground[0], ground[1], game::ground_height(heights, ground[0], ground[1])};
    }

    // The view an eye button of the minimap keeps, by its key.
    std::optional<scene::OrbitCamera>& kept_view(std::string_view key) { return kept_views.at(static_cast<std::size_t>(key.back() - '1')); }

    // What a HUD button does.
    void press_button(const std::string& key) {
        if (disabled.contains(key)) return;
        if (key == "pause") {
            session.set_paused(!session.paused());
        } else if (key.starts_with("speed ")) {
            session.set_speed(std::atoi(key.c_str() + 6));
        } else if (key.starts_with("command ")) {
            for (const game::Offer& offer : bar) {
                if (session.commands()[offer.command].name == std::string_view(key).substr(8)) return choose(offer.command);
            }
        } else if (key == "equipment") {
            equipment_open = !equipment_open;
        } else if (key.starts_with("unit ")) {
            const std::string unit = key.substr(5);
            crewing = Sending{.calling = {.unit = unit, .to = {}, .crew = default_crew(unit)}};
            aim_command.reset();
            aim_sending.reset();
        } else if (crewing && press_crew_button(key)) {
            return;
        } else if (const auto chosen_department = std::ranges::find(departments, key, &Department::key); chosen_department != std::end(departments)) {
            if (offers_of(*chosen_department).empty()) return;
            department = department == chosen_department ? nullptr : chosen_department;
            browser_first = 0;
            crewing.reset();
        } else if (key == "browser close") {
            department = nullptr;
            crewing.reset();
        } else if (key == "browser up") {
            browser_first -= std::min<std::size_t>(browser_first, 1);
        } else if (key == "browser down") {
            ++browser_first;
        } else if (key == "objectives") {
            if (!objectives_locked) objectives_open = !objectives_open;
        } else if (key == "minimap") {
            minimap_open = !minimap_open;
        } else if (const auto filter = std::ranges::find(minimap_filters, key, &MinimapFilter::key); filter != std::end(minimap_filters)) {
            bool& shows = minimap_shows[static_cast<std::size_t>(filter - std::begin(minimap_filters))];
            shows = !shows;
        } else if (key.starts_with("view ")) {
            // As its tooltips say, the first click keeps the view and the next goes back to it; a right
            // click forgets it.
            std::optional<scene::OrbitCamera>& kept = kept_view(key);
            if (!kept) kept = camera;
            else if (!camera_held() && world().level.camera.moves) camera = *kept;
        } else if (key == "next" && !next_up && !no_next) {
            next_mission();
        } else if (key == "notice ok" || key == "notice cancel") {
            order("--" + key, [&](std::int64_t due) { session.answer_notice(key == "notice ok", due); });
        } else if (key == "main menu") {
            to_menu = true;
        }
    }

    // What a button of the crew screen does; false for another button. Sending closes the screen and
    // the browser with it (chosen without evidence).
    bool press_crew_button(const std::string& key) {
        std::vector<std::string>& crew = *crewing->calling.crew;
        const content::UnitOffer* offer = session.offer(crewing->calling.unit, true);
        if (!offer) return false;
        if (key.starts_with("add ")) {
            if (crew.size() < seats(*offer)) crew.push_back(key.substr(4));
        } else if (key.starts_with("remove ")) {
            crew.erase(crew.begin() + (std::atoi(key.c_str() + 7) - 1));
        } else if (key == "more") {
            ++crewing->count;
            if (!affordable(*crewing)) --crewing->count;
        } else if (key == "fewer") {
            crewing->count = std::max(crewing->count - 1, 1);
        } else if (key == "send" || key == "send to") {
            if (!affordable(*crewing) || (key == "send" && offer->to_target_only)) return true;
            if (key == "send") send(*crewing);
            else aim_sending = crewing;
            crewing.reset();
            department = nullptr;
        } else if (key == "crew close") {
            crewing.reset();
        } else {
            return false;
        }
        return true;
    }

    // How many persons a vehicle takes, of those the crew screen has places for.
    static std::size_t seats(const content::UnitOffer& offer) { return std::min(static_cast<std::size_t>(std::max(offer.space, 0)), crew_places); }

    // Forgets the keys and buttons held, whose release something else took.
    void let_go() {
        keys_held.clear();
        press.reset();
        hud_down.reset();
    }

    // The keyboard's bindings from Specs/keys.xml, the first root's that has one. Bindings of the
    // mouse are left out: its buttons and wheel are handled apart.
    void read_bindings() {
        std::vector<content::KeyBinding> bindings;
        try {
            bindings = content::read_logical(options.roots, "mod:Specs/keys.xml", [](std::span<const std::byte> data) { return content::read_key_bindings(data); });
        } catch (const content::Error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Playing without key bindings: %s", error.what());
            return;
        }
        for (const content::KeyBinding& binding : bindings) {
            if (!binding.key.starts_with("Keyboard0.")) continue;
            if (const std::optional<SDL_Scancode> code = scancode_of(std::string_view(binding.key).substr(10))) key_actions[*code] = binding.action;
        }
    }

    bool action_held(std::string_view action) const {
        return std::ranges::any_of(keys_held, [&](SDL_Scancode code) {
            const auto found = key_actions.find(code);
            return found != key_actions.end() && found->second == action;
        });
    }

    // A key pressed: the action keys.xml binds to it. Built: SwitchPause and SpeedOne to
    // SpeedThree, as the navigator's pause and speed buttons; SendHome, which sends the selection
    // home; ToggleBL, which switches the selected vehicles' blue lights; JumpToSquad and
    // JumpToIdleSquad; Entry, the jump to the entry point; SwitchObjectives, which opens and closes
    // the objectives window; the departments', which open and close the vehicle browser; SaveGame and
    // LoadGame, which write the quick save and go back to it. Left out: CenterCamZ, ToggleRotate, the
    // groups, OnKey7 to OnKey0, OnVoice, Kill, Burn and Chat. Up, Down, Left, Right, the tilts and the zooms act while held.
    void key_pressed(SDL_Scancode code) {
        const auto found = key_actions.find(code);
        if (found == key_actions.end()) return;
        const std::string& action = found->second;
        constexpr std::string_view speeds[]{"SpeedOne", "SpeedTwo", "SpeedThree"};
        if (action == "SwitchPause") {
            press_button("pause");
        } else if (const auto speed = std::ranges::find(speeds, action); speed != std::end(speeds)) {
            press_button("speed " + std::to_string(hud_speeds[speed - std::begin(speeds)]));
        } else if (action == "SendHome" && !selected().empty()) {
            order("--home 'selection'", [&](std::int64_t due) { session.send_home("selection", due); });
        } else if (action == "ToggleBL" && !selected().empty()) {
            order("--blue-lights 'selection'", [&](std::int64_t due) { session.toggle_blue_lights("selection", due); });
        } else if ((action == "JumpToSquad" || action == "JumpToIdleSquad") && world().level.camera.moves) {
            jump_to_squad(action == "JumpToIdleSquad");
        } else if (action == "Entry") {
            order("--entry", [&](std::int64_t due) { session.jump_to_entry(due); });
        } else if (action == "SwitchObjectives") {
            press_button("objectives");
        } else if (const auto opened = std::ranges::find(departments, action, &Department::action); opened != std::end(departments)) {
            press_button(std::string(opened->key));
        } else if (action == "SaveGame") {
            quick_save();
        } else if (action == "LoadGame" && !next_up) {
            quick_load();
        }
    }

    // The session as it stands between ticks, written over the quick save. A state a save cannot
    // hold is refused in the infobar, as an order is. One quick save, named quicksave in the saves
    // folder, written at any tick boundary, during a cutscene or a camera transition too (chosen
    // without evidence of the original's, probe 57).
    void quick_save() {
        try {
            game::write_save(options.quick_save, session.save());
        } catch (const std::exception& error) {
            message = error.what();
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Not saved: %s", error.what());
            return;
        }
        message.clear();
        SDL_Log("Saved %s at %s s", path_text(options.quick_save).c_str(), seconds_text(world().now_ms).c_str());
    }

    // The quick save resumed on the map it was made on, for play() to play in this session's
    // place. A save that cannot be read or resumed is refused in the infobar.
    void quick_load() {
        const std::string name = path_text(options.quick_save);
        try {
            const std::string bytes = game::read_save(options.quick_save);
            std::string map_name = game::Session::saved_map(bytes, name);
            content::E4mMap saved = content::reading(map_name, [&] { return content::read_e4m(content::read_file(content::find_logical(options.roots, map_name))); });
            std::unique_ptr<game::Session> resumed = game::Session::resume(options.roots, saved, map_name, bytes, name, &routes);
            loaded = Loaded{.session = std::move(resumed), .map = std::move(saved), .map_name = std::move(map_name)};
        } catch (const std::exception& error) {
            message = error.what();
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Not loaded: %s", error.what());
            return;
        }
        SDL_Log("Loaded %s at %s s", name.c_str(), seconds_text(loaded->session->world().now_ms).c_str());
    }

    // Whether a cutscene or a script's camera transition holds the camera: the view shows the
    // session's camera then, and the player's input does not move it.
    bool camera_held() { return world().level.cutscene || world().level.camera.end_ms >= 0; }

    // Once a frame, after the ticks: while the session holds the camera, or once a script has
    // moved it, the view shows the session's camera, between ticks along its transition; else a
    // view the player has moved goes to the session as a --camera order, one a tick boundary.
    void follow_camera() {
        const game::World& state = world();
        const game::View now = game::camera_at(state.level.camera, static_cast<double>(state.now_ms) + between() * static_cast<double>(state.step_ms));
        if (camera_held() || (now != seen && now != sent)) {
            camera = orbit_of(now, heights);
            sent = view_of(camera);
        }
        seen = now;
        const game::View player = view_of(camera);
        if (player == sent || camera_held() || state.now_ms < sent_due) return;
        const std::int64_t due = state.now_ms + state.step_ms;
        session.set_camera(player, due);
        replay += " --camera " + seconds_text(due) + " " + float_text(player.eye[0]) + " " + float_text(player.eye[1]) + " " + float_text(player.eye[2]) + " " +
                  float_text(player.yaw) + " " + float_text(player.pitch);
        sent = player;
        sent_due = due;
    }

    // The installed em4.cfg's e4_mincampitch, e4_maxcampitch, e4_mincamz and e4_maxcamz: the
    // player tilts the view from 47 to 74 degrees below the horizon and raises it from 1,400 to
    // 3,500 units, here measured above the point looked at (chosen without evidence, probe 52).
    // A view outside them may move toward them, never further out.
    static constexpr float min_pitch = 47, max_pitch = 74, min_height = 1400, max_height = 3500;

    void tilt_to(float pitch) { camera.pitch_degrees = std::clamp(pitch, std::min(min_pitch, camera.pitch_degrees), std::max(max_pitch, camera.pitch_degrees)); }

    void zoom_to(float distance) {
        const float sine = std::sin(camera.pitch_degrees * std::numbers::pi_v<float> / 180);
        if (sine <= 0) return;
        const float now = camera.distance * sine;
        camera.distance = std::clamp(distance * sine, std::min(min_height, now), std::max(max_height, now)) / sine;
    }

    // The camera keys held through a frame of the given real seconds: Up, Down, Left and Right, and
    // the pointer at that edge of the window, slide the view its distance a second, TiltCamDown and TiltCamUp make it 30 degrees a second
    // steeper or flatter, ZoomIn and ZoomOut halve or double its distance a second (rates and
    // the tilts' sense chosen without evidence, probe 52: e4_scrollspeed's unit is not known).
    void move_camera(float seconds) {
        const game::SceneCamera& held = world().level.camera;
        const auto axis = [&](std::string_view plus, std::string_view minus) { return (action_held(plus) ? 1.0f : 0.0f) - (action_held(minus) ? 1.0f : 0.0f); };
        constexpr float edge = 3;
        const auto at_edge = [&](float at, float size) { return !mouse_inside || press || hud_down ? 0.0f : at < edge ? -1.0f : at >= size - edge ? 1.0f : 0.0f; };
        const float up = std::clamp(axis("Up", "Down") - at_edge(mouse_y, height), -1.0f, 1.0f), right = std::clamp(axis("Right", "Left") + at_edge(mouse_x, width), -1.0f, 1.0f);
        if (held.moves) camera.move(up * camera.distance * seconds, right * camera.distance * seconds);
        if (const float tilt = axis("TiltCamDown", "TiltCamUp"); tilt != 0 && held.rotates) tilt_to(camera.pitch_degrees + tilt * 30 * seconds);
        if (const float zoom = axis("ZoomOut", "ZoomIn"); zoom != 0 && held.zooms) zoom_to(camera.distance * std::pow(2.0f, zoom * seconds));
    }

    // Centres the view on the next squad unit after the last jumped to, in spawn order: a person
    // or vehicle the player may select, and for JumpToIdleSquad one with no action. Which unit the
    // original takes and what it counts as idle are not known (chosen without evidence, probe 52).
    void jump_to_squad(bool idle) {
        const game::Registry& registry = world().registry;
        std::optional<Entity> first, next;
        for (const Entity entity : world().spawned) {
            const game::Identity& identity = registry.get<game::Identity>(entity);
            if (identity.kind != game::Kind::person && identity.kind != game::Kind::vehicle) continue;
            if (!game::select_refusal(world(), entity).empty() || (idle && registry.all_of<game::Actions>(entity))) continue;
            if (!first) first = entity;
            if (identity.spawn > jumped) {
                next = entity;
                break;
            }
        }
        const std::optional<Entity> unit = next ? next : first;
        if (!unit) return;
        jumped = registry.get<game::Identity>(*unit).spawn;
        camera.target = registry.get<game::Position>(*unit).value;
    }

    // Gives a place of the HUD a tooltip its dialog does not, a game string.
    void name(const content::UiPlaced& at, const std::string& string) {
        named.push_back({.kind = {}, .attributes = {{"tooltip", string}}, .children = {}});
        tooltips.push_back(at);
        tooltips.back().element = &named.back();
    }

    // Draws a HUD element as the painter does, and keeps it if it has a tooltip.
    void draw(ImDrawList& list, const content::UiPlaced& entry, std::string_view state = "normal", const std::string* text = nullptr) {
        painter.draw(list, entry, session.strings(), state, text);
        if (entry.element->attribute("tooltip")) tooltips.push_back(entry);
    }

    // A button's state: pressed while a left press that began on it is held, true while what it
    // stands for is on, highlighted under the mouse, and every other half second while a script has
    // it blink (chosen without evidence of the original's rate).
    std::string_view state_of(const std::string& key, bool on) const {
        if (hud_down && *hud_down == key) return "pressed";
        if (on) return "true";
        if (session.world().now_ms % 1000 < 500 && blinking.contains(game::lower(key))) return "highlighted";
        const HudButton* under = hud_button(mouse_x, mouse_y);
        return under && under->key == key ? "highlighted" : "normal";
    }

    void add_buttons(const std::vector<HudButton>& added) { hud_buttons.insert(hud_buttons.end(), added.begin(), added.end()); }

    // A command's icon in a state: the image its script names with SetIcon, else the one of its name,
    // else missing.dds, which Em4.exe names. The equipment menu's own is get.
    const UiPainter::Image* icon(const std::string& name, std::string_view state) {
        const std::string suffix = state == "normal" ? "_normal" : state == "highlighted" ? "_over" : state == "disabled" ? "_disable" : "_mousedown";
        const UiPainter::Image* image = painter.image("mod:UI/Game/Icons/Commands/" + name + suffix + ".dds");
        return image ? image : painter.image("mod:UI/Game/Icons/Commands/missing.dds");
    }

    // The bar's command under a button's key.
    const game::Offer* offer_of(std::string_view key) const {
        if (!key.starts_with("command ")) return nullptr;
        const auto found = std::ranges::find_if(bar, [&](const game::Offer& offer) { return session.commands()[offer.command].name == key.substr(8); });
        return found == bar.end() ? nullptr : &*found;
    }

    // Minutes and seconds, as "01:12".
    static std::string clock_text(std::int64_t ms) {
        const std::int64_t seconds = std::max<std::int64_t>(ms, 0) / 1000;
        char text[32];
        std::snprintf(text, sizeof text, "%02lld:%02lld", static_cast<long long>(seconds / 60), static_cast<long long>(seconds % 60));
        return text;
    }

    // An amount as the original writes it, "7.500,-".
    static std::string money_text(std::int64_t amount) {
        std::string text = std::to_string(std::abs(amount));
        for (std::size_t at = text.size(); at > 3; at -= 3) text.insert(at - 3, ".");
        return (amount < 0 ? "-" : "") + text + ",-";
    }

    // The units of a department the map offers, with their prices, in the order of their files.
    std::vector<std::pair<std::string, std::int32_t>> offers_of(const Department& of) {
        std::vector<std::pair<std::string, std::int32_t>> units = session.offers();
        const std::string folder = "/Vehicles/" + std::string(of.folder) + "/";
        std::erase_if(units, [&](const auto& unit) { return painter.unit_folder(unit.first).find(folder) == std::string::npos; });
        return units;
    }

    // The last hint the trace has given since it was last looked at.
    void read_trace() {
        const std::vector<std::string>& trace = world().trace;
        if (trace_seen > trace.size()) trace_seen = 0;
        for (; trace_seen < trace.size(); ++trace_seen) {
            const std::string& line = trace[trace_seen];
            const std::size_t at = line.find(" hint '");
            if (at == std::string::npos || !line.ends_with("'")) continue;
            hint = line.substr(at + 7, line.size() - at - 8);
            hint_ms = world().now_ms;
        }
    }

    // What the scripts have done to the HUD since it was last looked at.
    void read_presented() {
        const std::vector<game::Presented>& calls = session.presented();
        for (; presented_seen < calls.size(); ++presented_seen) {
            const game::Presented& made = calls[presented_seen];
            const auto argument = [&]<typename T>(std::size_t i, T otherwise) {
                const T* value = i < made.arguments.size() ? std::get_if<T>(&made.arguments[i]) : nullptr;
                return value ? *value : otherwise;
            };
            const auto switch_key = [](std::set<std::string>& keys, const std::string& key, bool on) {
                if (on) keys.insert(game::lower(key));
                else keys.erase(game::lower(key));
            };
            const std::string name = argument(0, std::string());
            const std::string_view call = std::string_view(made.call).substr(std::min(made.call.find("::") + 2, made.call.size()));
            if (made.call == "Mission::PlayComment") {
                comments.push_back(name);
            } else if (made.call == "Audio::PlayTextureVideo") {
                show_video(name, argument(1, std::string()), argument(2, false));
            } else if (!made.call.starts_with("ScriptInterface::")) {
                continue;
            } else if (call == "ShowTutorialInstruction") {
                const float x = argument(2, -1.0f);
                instruction = Instruction{.text = name, .x = x >= 0 ? std::optional(x) : std::nullopt, .y = argument(3, 0.0f)};
            } else if (call == "CloseTutorialInstruction") {
                instruction.reset();
            } else if (call == "HideNavigator" || call == "ShowNavigator") {
                navigator_shown = call == "ShowNavigator";
            } else if (call == "LockObjectivesWindow" || call == "UnlockObjectivesWindow") {
                objectives_locked = call == "LockObjectivesWindow";
            } else if (call == "CloseAllVehicleBrowsers") {
                department = nullptr;
                crewing.reset();
            } else if (call == "EnableNavigatorFireDepartmentButton") {
                switch_key(disabled, "fire department", !argument(0, true));
            } else if (call == "EnableNavigatorAmbulanceButton") {
                switch_key(disabled, "ambulance", !argument(0, true));
            } else if (call == "BlinkActionButton" || call == "BlinkEquipmentButton") {
                // One of the bar's buttons blinks at a time; a number, -1, stops it.
                std::erase_if(blinking, [](const std::string& key) { return key == "equipment" || key.starts_with("command "); });
                if (!name.empty()) blinking.insert(game::lower(name) == "getequipment" ? "equipment" : "command " + game::lower(name));
            } else if (call == "BlinkNavigatorFireDepartmentButton") {
                switch_key(blinking, "fire department", argument(0, false));
            } else if (call == "BlinkNavigatorAmbulanceButton") {
                switch_key(blinking, "ambulance", argument(0, false));
            } else if (call == "BlinkNavigatorObjectivesButton") {
                switch_key(blinking, "objectives", argument(0, false));
            } else if (call == "BlinkSendVehicleButton") {
                switch_key(blinking, "send", argument(0, false));
            } else if (call == "BlinkSendVehicleTargetButton") {
                switch_key(blinking, "send to", argument(0, false));
            } else if (call == "BlinkCrewButton") {
                switch_key(blinking, "add " + name, argument(1, false));
            } else if (call == "BlinkFireDepartmentVehicle" || call == "BlinkAmbulanceVehicle") {
                switch_key(blinking, "unit " + name, argument(1, false));
            }
        }
    }

    // Tells the session what the HUD shows, which scripts ask, once a tick at most.
    void tell_hud() {
        const game::World& state = world();
        const game::HudState now{.objectives = objectives_open,
                                 .fire_department = department && department->key == "fire department",
                                 .ambulance = department && department->key == "ambulance",
                                 .equipment = equipment_open,
                                 .aiming = aim_sending.has_value(),
                                 .unit = crewing ? crewing->calling.unit : std::string(),
                                 .crew = crewing ? static_cast<std::int32_t>(crewing->calling.crew->size()) : 0,
                                 .command = aim_command ? session.commands()[*aim_command].name : std::string()};
        if (now == told || state.now_ms < told_due) return;
        told_due = state.now_ms + state.step_ms;
        told = now;
        session.set_hud(told, told_due);
        replay += " --hud " + seconds_text(told_due) + " " + in_quotes(to_text(told));
    }

    // Shows a video in place of an image file's texture. One at a time: Data has one such texture.
    void show_video(const std::string& texture, const std::string& video, bool repeat) {
        screen.reset();
        try {
            screen.emplace(gpu, options.roots, video, repeat);
        } catch (const content::Error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s does not play: %s", video.c_str(), error.what());
        }
        view.replace_texture(content::trace_logical(options.roots, texture).selected, screen ? screen->texture : nullptr);
    }

    // Moves the videos on, and the supervisor to the next comment once one has ended.
    void speak(SDL_GPUCommandBuffer* commands) {
        const double seconds = std::chrono::duration<double>(std::exchange(spoken, {})).count();
        if (screen) screen->advance(commands, seconds);
        if (supervisor && supervisor->ended()) {
            supervisor.reset();
            comments.pop_front();
        }
        while (!supervisor && !comments.empty()) {
            try {
                supervisor.emplace(gpu, options.roots, "mod:Lang/en/Supervisor/" + comments.front() + ".mpg", false);
            } catch (const content::Error& error) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The supervisor is not shown: %s", error.what());
                comments.pop_front();
            }
        }
        if (supervisor) supervisor->advance(commands, seconds);
    }

    // The supervisor while a comment is spoken, at the right edge, where supervisor.xml has its button
    // that slides it out of view, which is not built (its height chosen without evidence).
    void supervisor_window(ImDrawList& list) {
        const content::UiElement* dialog = supervisor ? painter.dialog("base:UI/Game/Supervisor/supervisor.xml") : nullptr;
        if (!dialog) return;
        const float wide = dialog->number("width"), tall = dialog->number("height");
        const std::vector<content::UiPlaced> placed = content::place(*dialog, hud_width - wide, (hud_height - tall) / 2);
        for (const content::UiPlaced& entry : placed) {
            const std::string* id = entry.element->attribute("id");
            if (id && *id == "background") {
                if (const UiPainter::Image* image = painter.image("base:UI/Game/Supervisor/background.dds")) {
                    UiPainter::draw_image(list, *image, {entry.x, entry.y}, {entry.x + image->width, entry.y + image->height});
                }
            } else if (id && *id == "supervisor" && entry.element->kind == "staticbitmap") {
                list.AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(supervisor->texture))), {entry.x, entry.y},
                              {entry.x + entry.width, entry.y + entry.height});
            }
        }
    }

    // The tutorial's instruction, in a box as high as its text.
    void instruction_window(ImDrawList& list) {
        const content::UiElement* dialog = instruction ? painter.dialog("base:UI/Game/Tutorial/tutorialinstruction.xml") : nullptr;
        if (!dialog) return;
        const float x = instruction->x.value_or(dialog->number("x"));
        std::vector<content::UiPlaced> placed = content::place(*dialog, x - dialog->number("x"), instruction->y - dialog->number("y"));
        const content::UiPlaced* text = content::find(placed, "textInstruction");
        const UiPainter::Font* font = text && text->element->attribute("font") ? painter.font(*text->element->attribute("font")) : nullptr;
        if (!font) return;
        const std::string* found = session.strings().find(instruction->text);
        const std::size_t lines =
            UiPainter::lines(*font, found ? *found : instruction->text, text->element->number("charspaceh") / 10, text->width, text->element->number("textheight", 1)).size();
        const float tall = 2 * (text->y - instruction->y) + font->height * text->element->number("textheight", 1) * static_cast<float>(lines);
        for (content::UiPlaced& entry : placed) {
            const std::string* id = entry.element->attribute("id");
            if (id && *id == "bmpBackground") {
                entry.height = tall;
                hud_areas.push_back(entry);
                draw(list, entry);
            } else if (id && *id == "textInstruction") {
                draw(list, entry, "normal", &instruction->text);
            }
        }
    }

    // The question the mission asks, over everything else until it is answered.
    void notice_window(ImDrawList& list) {
        const content::UiElement* dialog = session.notice().empty() ? nullptr : painter.dialog("base:UI/Game/Tutorial/TutorialNotice.xml");
        if (!dialog) return;
        hud_buttons.clear();
        tooltips.clear();
        hud_areas.push_back({.element = nullptr, .x = 0, .y = 0, .width = hud_width, .height = hud_height});
        for (const content::UiPlaced& entry : content::place(*dialog, 0, 0)) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            if (id == "btnOk" || id == "btnCancel") {
                const std::string key = id == "btnOk" ? "notice ok" : "notice cancel";
                hud_buttons.push_back({key, entry});
                draw(list, entry, state_of(key, false));
            } else {
                draw(list, entry, "normal", id == "textMessage" ? &session.notice() : nullptr);
            }
        }
    }

    // The navigator at the bottom left: its top 170 rows, where its background's opaque part ends,
    // inside the window (chosen without evidence of how the original places it, probe 52). The
    // selected units' commands fill the command slots, those not possible now with their disabled
    // icon; if they are more than the 20 slots, those are left out first (chosen without evidence).
    // MoveTo's icon is lit while no other command is chosen, as in the original. A department with
    // no unit on the map has its button disabled. The clock shows how long a mission has run, and in
    // freeplay the time of day; beside the lying figure is the number of casualties still there.
    void navigator(ImDrawList& list) {
        const content::UiElement* dialog = painter.dialog("base:UI/Game/Navigator/navigator.xml");
        if (!dialog) return;
        const game::World& state = world();
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, hud_height - 170);
        hud_areas.push_back({.element = dialog, .x = 0, .y = hud_height - 170, .width = placed.front().width, .height = 170});
        refresh_bar();
        std::vector<std::string> commands, equipment;
        const bool crowded = std::ranges::count(bar, false, &game::Offer::equipment) > 20;
        for (const game::Offer& offer : bar) {
            if (!offer.equipment && crowded && !offer.possible) continue;
            (offer.equipment ? equipment : commands).push_back(session.commands()[offer.command].name);
        }
        const std::vector<HudButton> added = navigator_buttons(placed, commands, equipment, equipment_open);
        add_buttons(added);
        const content::GameStrings& strings = session.strings();
        // The time of day as hours and minutes, which freeplay shows.
        const game::Level& level = state.level;
        const double day = level.day_s + static_cast<double>(state.now_ms - level.day_set_ms) / 1000 * level.time_speed;
        const auto minutes = static_cast<long long>(std::floor(day / 60));
        char time[16];
        std::snprintf(time, sizeof time, "%02lld:%02lld", (minutes / 60 % 24 + 24) % 24, (minutes % 60 + 60) % 60);
        const std::string money = money_text(state.money), clock = session.freeplay() ? std::string(time) : clock_text(state.now_ms);
        const auto casualties = std::ranges::count_if(state.spawned, [&](Entity entity) {
            const game::Traits* traits = state.registry.try_get<game::Traits>(entity);
            return traits && traits->injured && !traits->dead;
        });
        const std::string victims = std::to_string(casualties);
        const std::string countdown = level.countdown_end_ms >= 0 ? clock_text(level.countdown_end_ms - state.now_ms) : std::string();
        const UiPainter::Font* label_font = painter.font("base:Fonts/arial_8_bold");
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            // The command slots are drawn below; the button that opens a closed navigator is not built.
            if (id.starts_with("button") || id == "btnOpen") continue;
            if (const auto found = std::ranges::find(departments, id, &Department::id); found != std::end(departments)) {
                draw(list, entry, offers_of(*found).empty() || disabled.contains(std::string(found->key)) ? "disabled" : state_of(std::string(found->key), department == found));
            } else if (id == "btnSpeed0") {
                draw(list, entry, state_of("pause", session.paused()));
            } else if (id.starts_with("btnSpeed") && id.size() == 9 && id[8] >= '1' && id[8] <= '3') {
                const std::string key = "speed " + std::to_string(hud_speeds[id[8] - '1']);
                draw(list, entry, state_of(key, !session.paused() && session.speed() == hud_speeds[id[8] - '1']));
            } else if (id == "budget") {
                draw(list, entry, "normal", &money);
            } else if (id == "timeofday") {
                draw(list, entry, "normal", &clock);
            } else if (id == "survivors") {
                draw(list, entry, "normal", &victims);
            } else if (id == "countdown" || id == "bmpCountdownBG") {
                if (!countdown.empty()) draw(list, entry, "normal", id == "countdown" ? &countdown : nullptr);
            } else {
                draw(list, entry);
            }
        }
        for (const HudButton& button : added) {
            const game::Offer* offer = offer_of(button.key);
            if (!offer && button.key != "equipment") continue;
            std::string name = "get";
            std::string_view shown = state_of(button.key, equipment_open);
            if (offer) {
                const game::Command& command = session.commands()[offer->command];
                name = command.icon.empty() ? command.name : command.icon;
                shown = offer->possible ? state_of(button.key, aim_command ? *aim_command == offer->command : command.name == "MoveTo") : "disabled";
            }
            if (const UiPainter::Image* image = icon(name, shown)) {
                const content::UiPlaced& at = button.placed;
                UiPainter::draw_image(list, *image, {at.x, at.y}, {at.x + at.width, at.y + at.height});
            }
        }
        // The name of the command under the mouse, above it.
        const HudButton* under = hud_button(mouse_x, mouse_y);
        if (under && (under->key == "equipment" || under->key.starts_with("command ")) && label_font) {
            const std::string name = under->key == "equipment" ? "GetEquipment" : under->key.substr(8);
            const std::string* text = strings.find(name);
            UiPainter::draw_text(list, *label_font, text ? *text : name, {under->placed.x, under->placed.y - label_font->height}, IM_COL32_WHITE, -6);
        }
    }

    // The picture of a person or vehicle in its unit's folder, by its prototype: "big", or in a
    // state, as "on", "icon", or "portr", which leaves room for a bar of health. Null for one
    // Specs/portraits.xml does not list, as a civilian.
    const UiPainter::Image* picture(std::string_view prototype, std::string_view size, std::string_view state = {}) {
        const content::Portrait* portrait = painter.portrait(prototype);
        const std::string folder = portrait ? painter.unit_folder(portrait->unit) : std::string();
        if (folder.empty()) return nullptr;
        std::string name(size);
        if (!portrait->big.empty()) name += "_" + portrait->big;
        if (!state.empty()) name += "_" + std::string(state);
        return painter.image(folder + name + ".dds");
    }

    // A picture in a place a dialog has for one, its texels at the place's size.
    static void put(ImDrawList& list, const content::UiPlaced* at, const UiPainter::Image* image) {
        if (at && image) UiPainter::draw_image(list, *image, {at->x, at->y}, {at->x + at->width, at->y + at->height});
    }

    // How much of its health a unit has, from 0 to 1: of an injured person its life, as its health is
    // gone.
    float health_of(Entity entity) {
        const game::Registry& registry = world().registry;
        float share = 1;
        if (const game::Cabin* cabin = registry.try_get<game::Cabin>(entity); cabin && cabin->max_energy > 0) share = cabin->energy / cabin->max_energy;
        if (const game::Traits* traits = registry.try_get<game::Traits>(entity)) {
            share = (traits->injured ? traits->life : std::min(traits->health, traits->life)) / world().max_life;
        }
        return std::clamp(share, 0.0f, 1.0f);
    }

    // The infobar at the bottom right, where the original draws it: against the navigator, 200 units
    // right of the place infobar.xml gives. It shows the first unit selected, its picture with its
    // health beside it, who sits in it and whom it transports, and under them its name and the
    // command a right click gives, "Rescue ambulance - Move"; or why the last order was refused.
    // Which of several units the original shows is not known. While a doctor treats someone the right
    // panel shows the patient: its pulse, its health and whether the ambulance and the helicopter may
    // take it (POI_DOCTOR_02). Left out: the repair picture and the window's close button.
    void infobar(ImDrawList& list) {
        const content::UiElement* dialog = painter.dialog("base:UI/Game/InfoBar/infobar.xml");
        if (!dialog) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 200, 0);
        hud_areas.push_back(placed.front());
        const auto show = [&](std::string_view id, const std::string* text = nullptr) {
            if (const content::UiPlaced* entry = content::find(placed, id)) draw(list, *entry, "normal", text);
        };
        show("bg");
        show("btnClose");
        const auto text_of = [&](const std::string& name) {
            const std::string* text = session.strings().find(name);
            return text ? *text : name;
        };
        std::string line = message;
        if (line.empty() && aim_sending) line = text_of("ID_NAME_" + aim_sending->calling.unit) + " - " + text_of("ID_TOOLTIP_SEND_TARGET");
        const std::vector<Entity> units = selected();
        if (!units.empty()) {
            const Entity unit = units.front();
            const game::Registry& registry = world().registry;
            const auto fill = [&](const content::UiPlaced* at, const UiPainter::Image* image) { put(list, at, image); };
            // A bar of health, full from the bottom up.
            const auto bar = [&](const content::UiPlaced* at, Entity whose) {
                const UiPainter::Image* white = at ? painter.image("base:UI/Game/white4x4.dds") : nullptr;
                if (!white) return;
                const game::Traits* traits = registry.try_get<game::Traits>(whose);
                const float bottom = at->y + at->height, top = bottom - std::round(at->height * health_of(whose));
                // The injured have a red one (SUPERV_TUT08), the others the green infobar.xml gives.
                if (top < bottom) UiPainter::draw_image(list, *white, {at->x, top}, {at->x + at->width, bottom}, traits && traits->injured ? IM_COL32(0xFF, 0, 0, 0xFF) : IM_COL32(0, 0xFF, 0, 0xFF));
            };
            // The panels repeat each other's IDs, so an element is looked for in its own.
            const auto panel = [&](std::string_view box) {
                const content::UiPlaced* at = content::find(placed, box);
                return at ? content::place(*at->element, at->x - at->element->number("x"), at->y - at->element->number("y")) : std::vector<content::UiPlaced>();
            };
            const std::vector<content::UiPlaced> selection = panel("selection");
            fill(content::find(selection, "selected"), picture(registry.get<game::Identity>(unit).prototype, "big"));
            bar(content::find(selection, "selstate"), unit);
            const auto seats = [&](std::string_view box, const std::vector<Entity>& people) {
                const std::vector<content::UiPlaced> parts = panel(box);
                for (std::size_t i = 0; i < people.size(); ++i) {
                    const UiPainter::Image* icon = picture(registry.get<game::Identity>(people[i]).prototype, "portr", "on");
                    fill(content::find(parts, "seat" + std::to_string(i)), icon ? icon : painter.image("base:UI/Game/InfoBar/icon_civil_on.dds"));
                    bar(content::find(parts, "seat" + std::to_string(i) + "state"), people[i]);
                }
            };
            if (const game::Cabin* cabin = registry.try_get<game::Cabin>(unit)) {
                seats("passengers", cabin->passengers);
                seats("transports", cabin->transports);
            }
            if (watched) {
                const std::vector<content::UiPlaced> info = panel("info");
                const Entity patient = watched->patient;
                const std::string& prototype = registry.get<game::Identity>(patient).prototype;
                const UiPainter::Image* portrait = picture(prototype, "big");
                if (!portrait) {
                    const std::int32_t gender = session.gender(patient);
                    portrait = painter.image("base:UI/Game/InfoBar/civil_" + std::string(gender == 1 ? "female" : gender == 2 ? "child" : "male") + ".dds");
                }
                fill(content::find(info, "selectedinfo"), portrait);
                // The strip holds four heartbeats, 128 texels each, and runs to the left, one beat a
                // sound of the heartbeat. Which way and how fast is chosen without evidence.
                const content::UiPlaced* box = content::find(info, "ekg");
                const UiPainter::Image* strip = box ? painter.image(watched->dead ? "base:UI/Game/infobar/puls0.dds" : "base:UI/Game/infobar/puls1.dds") : nullptr;
                if (strip) {
                    constexpr float beat = 128, beat_seconds = 0.99f;
                    const float from = std::fmod((seconds_drawn() - watched->since) / beat_seconds * beat, beat) / strip->width;
                    list.AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(strip->texture))), {box->x, box->y}, {box->x + box->width, box->y + box->height},
                                  {from, 0}, {from + box->width / strip->width, 1});
                }
                bar(content::find(info, "selstate"), patient);
                // Mission 1 takes a patient for ready to go by ambulance from nine tenths of its life
                // on (1.script). The helicopter takes one worse off; from where on is chosen without
                // evidence.
                const float life = health_of(patient);
                const auto mark = [&](const std::string& vehicle, bool may) {
                    const content::UiPlaced* entry = content::find(info, "transp" + vehicle + (may ? "on" : "off"));
                    if (!entry) return;
                    draw(list, *entry);
                    name(*entry, std::string("ID_TOOLTIP_") + (may ? "TRANSP" : "NO_TRANSP") + (vehicle == "rtw" ? "RTW" : "RHC"));
                };
                mark("rtw", life >= 0.9f);
                mark("rhc", life >= 0.5f);
            }
            if (line.empty()) {
                const game::Identity& identity = registry.get<game::Identity>(unit);
                const content::Portrait* portrait = painter.portrait(identity.prototype);
                line = (portrait ? text_of("ID_PORTRAIT_" + portrait->text) : identity.name) + " - " +
                       text_of(aim_command ? session.commands()[*aim_command].name : "MoveTo");
            }
        }
        show("infotext", &line);
    }

    // The minimap at the top right: the picture beside the map, or the one a script gave, with the fires,
    // the units the player commands, the casualties and the gangsters that flee marked on it, and the
    // view's sign where it looks. btnOpen lies over btnClose, as on the original, which shows it on the
    // open minimap. The teammates', missions' and pings' marks are left out. Which marks lie over which is
    // chosen without evidence.
    void minimap(ImDrawList& list) {
        minimap_picture.reset();
        const content::UiElement* dialog = painter.dialog("base:UI/Game/radar/radar.xml");
        const content::UiElement* box = dialog ? dialog->child("box") : nullptr;
        if (!box) return;
        const std::vector<content::UiPlaced> placed = content::place(*box, hud_width - box->number("width"), window_top(*box, minimap_open));
        const std::vector<HudButton> added = minimap_buttons(placed, minimap_open);
        add_buttons(added);
        if (minimap_open) hud_areas.push_back(placed.front());
        else if (!added.empty()) hud_areas.push_back(added.front().placed);
        // The pictures of a button's states that radar.xml does not name.
        const auto picture_of = [](std::string_view name, std::string_view state) { return "base:UI/Game/Radar/" + std::string(name) + "_" + std::string(state) + ".dds"; };
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            if (id == "btnClose") continue;
            if (id == "btnOpen") {
                draw(list, entry, state_of("minimap", false));
            } else if (id == "radar_map") {
                minimap_picture = MinimapPicture{.ground = ground_bounds, .placed = entry};
                const std::string& given = world().level.minimap;
                const UiPainter::Image* image = painter.image((given.empty() ? options.map.substr(0, options.map.rfind('.')) : given) + ".dds");
                if (image) put(list, &entry, image);
                else draw(list, entry);
                // The clip rectangle counts in the window's units, unlike what hud() scales to them.
                const float across = width / hud_width, down = height / hud_height;
                list.PushClipRect({entry.x * across, entry.y * down}, {(entry.x + entry.width) * across, (entry.y + entry.height) * down}, true);
                minimap_marks(list, *dialog);
                if (const content::UiPlaced* sign = content::find(placed, "radar_square")) view_sign(list, *sign);
                list.PopClipRect();
            } else if (id == "radar_square") {
                continue;
            } else if (const auto filter = std::ranges::find(minimap_filters, id, &MinimapFilter::id); filter != std::end(minimap_filters)) {
                const std::string_view state = state_of(std::string(filter->key), false);
                if (minimap_shows[static_cast<std::size_t>(filter - std::begin(minimap_filters))]) {
                    put(list, &entry, painter.image(picture_of(filter->image, state == "highlighted" ? "cl_ov" : "cl")));
                    tooltips.push_back(entry);
                } else {
                    draw(list, entry, state);
                }
            } else if (id.starts_with("radar_position")) {
                const std::string number = id.substr(14), key = "view " + number;
                const std::string_view state = state_of(key, false);
                if (kept_view(key)) {
                    put(list, &entry, painter.image(picture_of("cam" + number + "_set", state == "highlighted" ? "ov" : state == "pressed" ? "cl" : "on")));
                    name(entry, "ID_TOOLTIP_RADAR_POSITION_SET");
                } else {
                    draw(list, entry, state);
                    name(entry, "ID_TOOLTIP_RADAR_POSITION" + number);
                }
            } else {
                draw(list, entry);
            }
        }
    }

    // The marks on the minimap, by the elements of radar.xml that give their pictures.
    void minimap_marks(ImDrawList& list, const content::UiElement& dialog) {
        const game::Registry& registry = world().registry;
        const auto mark = [&](std::string_view kind, const scene::Vec3& point) {
            const content::UiElement* look = dialog.child(kind);
            if (!look) return;
            const std::array<float, 2> at = minimap_picture->at(point[0], point[1]);
            const float wide = look->number("width"), high = look->number("height");
            painter.draw(list, {.element = look, .x = at[0] - wide / 2, .y = at[1] - high / 2, .width = wide, .height = high}, session.strings());
        };
        const auto [fires, casualties, persons, vehicles] = minimap_shows;
        if (fires) {
            for (const auto& [entity, fire] : registry.view<game::Fire>().each()) {
                if (std::ranges::any_of(fire.objects, &game::FireObject::burning)) mark("fire", registry.get<game::Position>(entity).value);
            }
            for (const auto& [id, fire] : world().loose_fires) {
                if (fire.burning) mark("fire", fire.offset);
            }
        }
        std::vector<scene::Vec3> injured, fleeing;
        for (const Entity entity : world().spawned) {
            const game::Identity& identity = registry.get<game::Identity>(entity);
            const bool person = identity.kind == game::Kind::person;
            if ((!person && identity.kind != game::Kind::vehicle) || registry.any_of<game::Inside, game::Hidden>(entity)) continue;
            const scene::Vec3& at = registry.get<game::Position>(entity).value;
            if (person) {
                const game::Traits& traits = registry.get<game::Traits>(entity);
                if (traits.injured && !traits.dead) injured.push_back(at);
                const game::EscapePath* escape = registry.try_get<game::EscapePath>(entity);
                if (escape && escape->fleeing && registry.all_of<game::Armed>(entity)) fleeing.push_back(at);
            }
            if (!(person ? persons : vehicles) || !game::select_refusal(world(), entity).empty()) continue;
            const content::Portrait* portrait = painter.portrait(identity.prototype);
            const std::string folder = portrait ? painter.unit_folder(portrait->unit) : std::string();
            for (const Department& of : departments) {
                if (folder.find("/" + std::string(of.folder) + "/") != std::string::npos) mark(std::string(of.mark) + (person ? "person" : "vehicle"), at);
            }
        }
        if (casualties) {
            for (const scene::Vec3& at : injured) mark("injured", at);
        }
        if (persons) {
            for (const scene::Vec3& at : fleeing) mark("gangster", at);
        }
    }

    // The view's sign on the minimap, around the point looked at. Its picture points right, and is turned
    // to where the camera faces once stretched with the rest of the HUD, as the original's is.
    void view_sign(ImDrawList& list, const content::UiPlaced& sign) {
        const std::string* file = sign.element->attribute("image");
        const UiPainter::Image* image = file ? painter.image(*file) : nullptr;
        if (!image) return;
        const std::array<float, 2> at = minimap_picture->at(camera.target[0], camera.target[1]);
        const scene::Vec3 ahead = camera.forward();
        const float across = width / hud_width, down = height / hud_height;
        const auto corner = [&](float u, float v) {
            const float x = (u - 0.5f) * sign.width * across, y = (0.5f - v) * sign.height * down;
            return ImVec2{at[0] + (x * ahead[0] - y * ahead[1]) / across, at[1] - (x * ahead[1] + y * ahead[0]) / down};
        };
        list.AddImageQuad(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(image->texture))), corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1));
    }

    // The vehicle browser at the top left, open on a department: the units of it the map offers, in
    // rows with their browser images and prices, the unaffordable ones in their disabled image
    // (chosen, probe 52).
    void vehicle_browser(ImDrawList& list) {
        if (!department) return;
        const content::UiElement* dialog = painter.dialog("base:UI/Game/VehicleBrowser/VehicleBrowser.xml");
        if (!dialog) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, 0);
        hud_areas.push_back(placed.front());
        const std::vector<std::pair<std::string, std::int32_t>> offers = offers_of(*department);
        const content::UiPlaced* list_placed = content::find(placed, "listVehicles");
        if (!list_placed) return;
        const std::size_t rows = browser_rows(*list_placed);
        browser_first = std::min(browser_first, offers.size() > rows ? offers.size() - rows : 0);
        std::vector<std::string> units;
        for (const auto& [id, price] : offers) units.push_back(id);
        add_buttons(browser_buttons(placed, units, browser_first));
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            if (own && *own == "btnClose") {
                draw(list, entry, state_of("browser close", false));
                continue;
            }
            if (entry.element->kind == "prev" || entry.element->kind == "next") {
                draw(list, entry, state_of(entry.element->kind == "prev" ? "browser up" : "browser down", false));
                continue;
            }
            if (entry.element->kind != "em3vehiclelist") {
                draw(list, entry);
                continue;
            }
            for (std::size_t row = 0; row < rows && browser_first + row < offers.size(); ++row) {
                const auto& [unit, price] = offers[browser_first + row];
                const std::string price_text = std::to_string(price);
                for (const content::UiPlaced& part : browser_row(entry, row)) {
                    const std::string* part_id = part.element->attribute("id");
                    const std::string id = part_id ? *part_id : std::string();
                    if (id == "textPrice") {
                        draw(list, part, "normal", &price_text);
                    } else if (id == "btnSelect") {
                        const std::string_view shown = state_of("unit " + unit, crewing && crewing->calling.unit == unit);
                        const std::string suffix = price > world().money ? "dis" : shown == "normal" ? "on" : shown == "highlighted" ? "ov" : "cl";
                        const std::string folder = painter.unit_folder(unit);
                        if (const UiPainter::Image* image = folder.empty() ? nullptr : painter.image(folder + "browser_" + suffix + ".dds")) {
                            UiPainter::draw_image(list, *image, {part.x, part.y}, {part.x + part.width, part.y + part.height});
                        }
                    }
                    // The count, slots and remaining time of a unit are not kept, so not shown.
                }
            }
        }
    }

    // The crew screen beside the browser: the vehicle chosen there, who goes with it and what it
    // costs. A click on a mini-portrait below adds that person while a seat is free, and one on a
    // person seated takes them out. Chosen without evidence: the still picture in place of the
    // turning model, the grey tile on seats the vehicle does not have, and that the game runs on.
    // Left out: the window with more information, its button and the line of help that names it, and
    // freeplay's buying and selling, whose buttons are disabled, with its parking spaces.
    void crew_screen(ImDrawList& list) {
        if (!crewing) return;
        const content::UiElement* dialog = painter.dialog("base:UI/Game/VehicleBrowser/VehicleInfo.xml");
        const content::UnitOffer* offer = session.offer(crewing->calling.unit, true);
        if (!dialog || !offer) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, 0);
        const std::string& unit = crewing->calling.unit;
        const std::vector<std::string>& crew = *crewing->calling.crew;
        std::vector<std::string> persons;
        for (const auto& [id, count] : offer->crew) {
            if (session.offer(id, false) && persons.size() < crew_places) persons.push_back(id);
        }
        add_buttons(crew_buttons(placed, persons, crew.size()));
        const bool freeplay = session.freeplay();
        // The elements of the box of the other kind of game.
        std::set<const content::UiElement*> hidden;
        if (const content::UiPlaced* box = content::find(placed, freeplay ? "boxMission" : "boxFreeplay")) {
            for (const content::UiPlaced& part : content::place(*box->element, 0, 0)) hidden.insert(part.element);
        }
        Sending more = *crewing;
        ++more.count;
        const std::int64_t left = world().money - cost_of(*crewing);
        const std::optional<std::int32_t> based = session.based(unit);
        const std::map<std::string, std::string> texts{
            {"v_name_p", "ID_NAME_" + unit},
            {"textPrice", money_text(cost_of(*crewing))},
            {"textVehicleCounter", std::to_string(session.deployed(unit)) + (based ? " / " + std::to_string(*based) : "")},
            {"textCount", std::to_string(crewing->count)},
            {"budget_p", money_text(world().money)},
            {"budget_p_FP", money_text(world().money)},
            {"textRemainingBudget", money_text(left)},
            {"textRemainingBudget_FP", money_text(left)}};
        const std::map<std::string, std::pair<std::string, bool>> buttons{
            {"btnCountUp", {"more", affordable(more)}},
            {"btnCountDown", {"fewer", crewing->count > 1}},
            {"btnOk", {"send", affordable(*crewing) && !offer->to_target_only}},
            {"btnTargetOk", {"send to", affordable(*crewing)}},
            {"btnCancel", {"crew close", true}}};
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            if (hidden.contains(entry.element) || id == "bmpPauseOverlay" || id == "overlay" || id == "btnInfo" || id == "textHelp" || id.starts_with("textRemainingParkingSpace")) continue;
            if (id == "box_p") {
                hud_areas.push_back(entry);
            } else if (id == "bmpWndBackground" && freeplay) {
                put(list, &entry, painter.image("base:UI/Game/VehicleBrowser/info_background_fp.dds"));
            } else if (id == "v_bitmap_p") {
                // Without the bar of health at its right, to fill the place.
                if (const UiPainter::Image* image = picture(offer->prototype, "big")) {
                    UiPainter::draw_image(list, *image, {entry.x, entry.y}, {entry.x + entry.width, entry.y + entry.height}, IM_COL32_WHITE,
                                          {image->width * entry.width / 99, image->height * entry.height / 92});
                }
            } else if (id.starts_with("btnFreeplay")) {
                if (freeplay) draw(list, entry, "disabled");
            } else if (const auto text = texts.find(id); text != texts.end()) {
                draw(list, entry, "normal", &text->second);
            } else if (const auto button = buttons.find(id); button != buttons.end()) {
                draw(list, entry, button->second.second ? state_of(button->second.first, false) : "disabled");
            } else {
                draw(list, entry);
            }
        }
        const auto portrait = [&](const std::string& slot, const std::string& person, const std::string& key) {
            const std::string_view shown = state_of(key, false);
            const content::UiPlaced* at = content::find(placed, slot);
            put(list, at, picture(session.offer(person, false)->prototype, "icon", shown == "normal" ? "on" : shown == "highlighted" ? "ov" : "cl"));
            if (at) name(*at, "ID_TOOLTIP_" + person);
        };
        for (std::size_t i = 0; i < crew_places; ++i) {
            const std::string at = std::to_string(i);
            if (i < crew.size()) portrait("bntActCrewp" + at, crew[i], "remove " + std::to_string(i + 1));
            else if (i >= seats(*offer)) put(list, content::find(placed, "bntActCrewp" + at), painter.image("base:UI/Game/VehicleBrowser/empty.dds"));
            if (i < persons.size()) portrait("bntPotCrewp" + at, persons[i], "add " + persons[i]);
            if (i < offer->equipment.size()) {
                const content::UiPlaced* place = content::find(placed, "bntEquipp" + at);
                if (const std::string folder = painter.unit_folder(offer->equipment[i]); !folder.empty()) put(list, place, painter.image(folder + "icon.dds"));
                if (place) name(*place, "ID_TOOLTIP_" + offer->equipment[i]);
            }
        }
    }

    // The last hint's text in HelpTextWindow.xml, for 10 s, shown there rather than in the message
    // ticker, whose background is not installed (chosen, probe 52).
    void help_text(ImDrawList& list) {
        if (hint.empty() || world().now_ms - hint_ms > 10000) return;
        const content::UiElement* dialog = painter.dialog("base:UI/Game/HelpTextWindow/HelpTextWindow.xml");
        if (!dialog) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, 0);
        for (const content::UiPlaced& entry : placed) {
            const std::string* id = entry.element->attribute("id");
            draw(list, entry, "normal", id && *id == "helptext" ? &hint : nullptr);
        }
    }

    // The objectives window, BaseWindow/basewindow.xml, at the top of the window at its own x.
    // Tab, keys.xml's SwitchObjectives, and its open or close button open and close it; it starts
    // closed, raised so that its open button shows (chosen without evidence, probe 52). Of its
    // pages only the objectives are built: each objective's game string in the colour the dialog
    // defines as defObjectiveColorMission, and its state, ID_RUNNING or ID_SOLVED, in
    // defRunningColorNormal or defSolvedColorNormal, defines the executable names. Left out, as no
    // file gives their content: the page tabs, which carry no text and no page, the briefing text,
    // the quests, tips, scores, map and message ticker, and an objective's points and buttons.
    void objectives_window(ImDrawList& list) {
        constexpr std::string_view name = "base:UI/Game/BaseWindow/basewindow.xml";
        const content::UiElement* dialog = painter.dialog(name);
        const content::UiDefines* defines = painter.defines(name);
        if (!dialog || !defines) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, window_top(*dialog, objectives_open));
        std::vector<HudButton> added = objectives_buttons(placed, objectives_open);
        if (objectives_open) hud_areas.push_back(placed.front());
        else if (!added.empty()) hud_areas.push_back(added.front().placed);
        const auto colour = [&](std::string_view define) -> std::string {
            const auto found = defines->find(define);
            if (found == defines->end()) return "ffffff";
            for (const auto& [attribute, value] : found->second) {
                if (attribute == "color") return value;
            }
            return "ffffff";
        };
        const std::vector<game::Objective>& shown = world().level.objectives;
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            if (id == "background") {
                draw(list, entry);
            } else if (id == (objectives_open ? "btnClose" : "btnOpen")) {
                draw(list, entry, state_of("objectives", false));
            } else if (id.starts_with("ob_text") || id.starts_with("ob_status")) {
                const std::size_t row = static_cast<std::size_t>(std::atoi(id.c_str() + (id[3] == 't' ? 7 : 9)));
                if (row >= shown.size()) continue;
                const game::Objective& objective = shown[row];
                const std::string* found = session.strings().find(id[3] == 't' ? objective.name : objective.accomplished ? "ID_SOLVED" : "ID_RUNNING");
                content::UiElement style = *entry.element;
                style.attributes.insert(style.attributes.begin(),
                                        {"color", colour(id[3] == 't' ? "defObjectiveColorMission" : objective.accomplished ? "defSolvedColorNormal" : "defRunningColorNormal")});
                painter.draw_text_in(list, style, entry, found ? *found : objective.name);
            }
        }
        add_buttons(std::move(added));
    }

    // What the session's score lines give, read from the trace as the fail reason is: the score,
    // the money spent, and the ratings of the time, the budget, the property and the persons.
    struct Scored {
        std::string score, spent;
        float time = 0, budget = 0, things = 0, persons = 0;
    };
    Scored scored() {
        Scored out;
        for (const std::string& line : world().trace) {
            int score = 0;
            float efficiency = 0;
            if (const std::size_t at = line.find(" score "); at != std::string::npos &&
                std::sscanf(line.c_str() + at, " score %d: efficiency %f, time %f, budget %f, things %f, persons %f", &score, &efficiency, &out.time, &out.budget,
                            &out.things, &out.persons) == 6) {
                out.score = std::to_string(score);
            }
            if (const std::size_t at = line.find(" score: "); at != std::string::npos) {
                if (const std::size_t budget = line.find(", budget ", at); budget != std::string::npos) {
                    out.spent = std::to_string(std::llround(std::atof(line.c_str() + budget + 9)));
                }
            }
        }
        return out;
    }

    // How the mission ended, in MissionSucceeded.xml or MissionFailed.xml:
    // the title, the fail reason and the time; on success also the budget spent, the scales of the
    // time, budget, persons and property ratings the session scored, the efficiency as its score,
    // whose percent sign MissionResult/background.dds carries, and the button that continues the
    // campaign into the mission the session names, disabled once it has said none follows; and the
    // main menu's, in a game launched with it. Left out: the images grading each rating and the
    // medal, as no file says how a rating grades into bad, medium and good, and the button that
    // repeats the mission, which is not built.
    // MissionSucceeded.xml names a white image for its background, which the original must
    // replace; MissionResult/background.dds is drawn. The image and how a rating fills
    // its scale are chosen (probe 52).
    void outcome(ImDrawList& list) {
        const bool succeeded = session.outcome() == game::Outcome::succeeded;
        const content::UiElement* dialog = painter.dialog(succeeded ? "base:UI/Game/MissionResult/MissionSucceeded.xml" : "base:UI/Game/MissionResult/MissionFailed.xml");
        if (!dialog) return;
        const std::vector<content::UiPlaced> placed = content::place(*dialog, 0, 0);
        // Its bmpUnclick covers the screen: clicks do not reach the world.
        hud_areas.push_back(placed.front());
        std::string reason;
        for (const std::string& line : world().trace) {
            const std::size_t at = line.find(" fail reason '");
            if (at == std::string::npos) continue;
            const std::size_t end = line.find('\'', at + 14);
            if (end != std::string::npos) reason = line.substr(at + 14, end - at - 14);
        }
        const std::string time = clock_text(world().now_ms);
        const Scored score = succeeded ? scored() : Scored{};
        const std::pair<std::string_view, float> scales[]{
            {"bmpTimeScale", score.time}, {"bmpBudgetScale", score.budget}, {"bmpPersonDmgScale", score.persons}, {"bmpPropertyDmgScale", score.things}};
        for (const content::UiPlaced& entry : placed) {
            const std::string* own = entry.element->attribute("id");
            const std::string id = own ? *own : std::string();
            const std::string_view kind = entry.element->kind;
            if (const auto scale = std::ranges::find(scales, id, &std::pair<std::string_view, float>::first); scale != std::end(scales)) {
                // The first imagewidth texels of progress.dds hold its lit colours; a rating shows
                // that share of them, a texel a unit.
                const std::string* file = entry.element->attribute("image");
                const UiPainter::Image* image = file ? painter.image(*file) : nullptr;
                const float wide = entry.element->number("imagewidth") * std::clamp(scale->second, 0.0f, 1.0f);
                if (image && wide > 0) {
                    const float tall = entry.height > 0 ? entry.height : image->height;
                    UiPainter::draw_image(list, *image, {entry.x, entry.y}, {entry.x + wide, entry.y + tall}, IM_COL32_WHITE, {image->width, tall});
                }
                continue;
            }
            if (id == "btnNextMission" && succeeded) {
                draw(list, entry, no_next ? "disabled" : state_of("next", false));
                continue;
            }
            if (id == "btnMainMenu" && from_menu) {
                draw(list, entry, state_of("main menu", false));
                continue;
            }
            if (kind == "button" || (id.starts_with("bmp") && id != "bmpBackground") || id == "textMedal" || id == "messagetext") continue;
            if (id == "bmpBackground" && succeeded) {
                if (const UiPainter::Image* image = painter.image("base:UI/Game/MissionResult/background.dds")) {
                    UiPainter::draw_image(list, *image, {entry.x, entry.y}, {entry.x + image->width, entry.y + image->height});
                }
            } else if (id == "textReason") {
                draw(list, entry, "normal", &reason);
            } else if (id == "textTime") {
                draw(list, entry, "normal", &time);
            } else if (id == "textBudget") {
                draw(list, entry, "normal", &score.spent);
            } else if (id == "textEfficiency") {
                draw(list, entry, "normal", &score.score);
            } else {
                draw(list, entry);
            }
        }
        add_buttons(result_buttons(placed, from_menu));
    }

    // The tooltip of the HUD element under the mouse: its game string in arial_8_bold, on a dark
    // box below and right of the pointer, at once and without fading. No file gives the look or
    // the delay of a tooltip (chosen without evidence, probe 52).
    void tooltip(ImDrawList& list) {
        const auto [mouse_across, mouse_down] = in_hud(mouse_x, mouse_y);
        const std::string* name = tooltip_at(tooltips, mouse_across, mouse_down);
        const UiPainter::Font* font = name ? painter.font("base:Fonts/arial_8_bold") : nullptr;
        if (!font) return;
        const std::string* found = session.strings().find(*name);
        constexpr float spacing = -6;
        const std::vector<std::string> lines = UiPainter::lines(*font, found ? *found : *name, spacing);
        float wide = 0;
        for (const std::string& line : lines) wide = std::max(wide, UiPainter::text_width(*font, line, spacing));
        const float tall = font->height * static_cast<float>(lines.size());
        const float x = std::max(std::min(mouse_across + 16, hud_width - wide - 4), 4.0f), y = std::max(std::min(mouse_down + 20, hud_height - tall - 4), 4.0f);
        list.AddRectFilled({x - 3, y - 2}, {x + wide + 3, y + tall + 2}, IM_COL32(0, 0, 0, 0xC0));
        for (std::size_t i = 0; i < lines.size(); ++i) UiPainter::draw_text(list, *font, lines[i], {x, y + font->height * static_cast<float>(i)}, IM_COL32_WHITE, spacing);
    }

    // The session's black bars, over the HUD, which shows again before they have slid out.
    // em4.cfg's e4_blackbar_height of 128 units at the top and the bottom,
    // sliding in or out over their time; closing, they meet in the middle, hold for their black
    // time, then clear at once (chosen without evidence, probe 56).
    void black_bars(ImDrawList& list) {
        const game::World& state = world();
        const game::SceneCamera& held = state.level.camera;
        const double now = static_cast<double>(state.now_ms) + between() * static_cast<double>(state.step_ms);
        const float done = held.bars_s > 0 ? static_cast<float>(std::clamp((now - static_cast<double>(held.bars_ms)) / (held.bars_s * 1000.0), 0.0, 1.0)) : 1.0f;
        constexpr float full = 128;
        float bar = 0;
        if (held.bars == game::SceneCamera::Bars::shown) bar = full * done;
        else if (held.bars == game::SceneCamera::Bars::hidden) bar = full * (1 - done);
        else if (now < static_cast<double>(held.bars_ms) + (held.bars_s + held.black_s) * 1000.0) bar = full + (hud_height / 2 - full) * done;
        if (bar <= 0) return;
        list.AddRectFilled({0, 0}, {hud_width, bar}, IM_COL32_BLACK);
        list.AddRectFilled({0, hud_height - bar}, {hud_width, hud_height}, IM_COL32_BLACK);
    }

    // The HUD from the game's UI files, and over it the frame being dragged. Drawn every frame inside
    // the overlay's Dear ImGui frame. A cutscene hides it with the pointer, and clicks do nothing
    // then (chosen without evidence of what the original lets a player do).
    void hud() {
        hud_buttons.clear();
        hud_areas.clear();
        tooltips.clear();
        named.clear();
        read_trace();
        read_presented();
        ImDrawList& list = *ImGui::GetBackgroundDrawList();
        const float across = width / hud_width, down = height / hud_height;
        painter.stretch_text(down / across);
        const int first = list.VtxBuffer.Size;
        const bool cutscene = world().level.cutscene;
        if (cutscene) {
            press.reset();
            hud_areas.push_back({.element = nullptr, .x = 0, .y = 0, .width = hud_width, .height = hud_height});
        } else {
            // A script that hides the navigator, as the tutorial's start does, hides all of these with
            // it (chosen without evidence).
            if (navigator_shown) {
                navigator(list);
                infobar(list);
                minimap(list);
                vehicle_browser(list);
                crew_screen(list);
                objectives_window(list);
            }
            help_text(list);
            instruction_window(list);
        }
        black_bars(list);
        supervisor_window(list);
        if (session.outcome() != game::Outcome::running && !next_up) outcome(list);
        else notice_window(list);
        tooltip(list);
        for (int i = first; i < list.VtxBuffer.Size; ++i) {
            ImVec2& at = list.VtxBuffer[i].pos;
            at = {at.x * across, at.y * down};
        }
        if (press && press->button == SDL_BUTTON_LEFT && press->dragged) list.AddRect({press->x, press->y}, {mouse_x, mouse_y}, IM_COL32(255, 255, 255, 255));
        if (cutscene && session.outcome() == game::Outcome::running) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        else pointer(list);
    }

    // The ring under each unit selected, Textures/selector.dds, laid over the ground around the
    // unit's model. No file gives its size: it clears a vehicle's corners, and goes round a person
    // about as wide as one reaches out (chosen without evidence).
    std::vector<ModelView::Decal> rings() {
        std::vector<ModelView::Decal> out;
        const UiPainter::Image* image = painter.image("mod:Textures/selector.dds");
        if (!image) return out;
        for (const Entity unit : selected()) {
            const game::Identity& identity = world().registry.get<game::Identity>(unit);
            const Drawn& entry = drawn[identity.spawn];
            if (entry.instance == load::none || !entry.shown) continue;
            scene::Vec3 centre{};
            float half = 60;
            if (identity.kind != game::Kind::person) {
                const scene::Box box = view.model_bounds(entry.instance);
                if (box.empty()) continue;
                centre = {(box.low[0] + box.high[0]) / 2, (box.low[1] + box.high[1]) / 2, 0};
                half = std::hypot(box.high[0] - box.low[0], box.high[1] - box.low[1]) * 0.65f;
            }
            centre = entry.posed.transform_point(centre);
            // A little above the ground, which hides it otherwise, in squares that follow its slope.
            // Over a bridge it lies as high above the ground as the unit stands.
            constexpr int squares = 8;
            constexpr float lift = 5;
            const float base = centre[2] + lift - game::ground_height(heights, centre[0], centre[1]);
            const auto corner = [&](int column, int row) {
                const float u = static_cast<float>(column) / squares, v = static_cast<float>(row) / squares;
                const float x = centre[0] + (2 * u - 1) * half, y = centre[1] + (2 * v - 1) * half;
                return scene::SpriteVertex{.position = {x, y, base + game::ground_height(heights, x, y)}, .uv = {u, v}, .colour = {1, 1, 1, 1}};
            };
            ModelView::Decal& ring = out.emplace_back(ModelView::Decal{.texture = image->texture, .vertices = {}, .centre = centre});
            for (int row = 0; row < squares; ++row) {
                for (int column = 0; column < squares; ++column) {
                    for (const auto& [right, up] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}) ring.vertices.push_back(corner(column + right, row + up));
                }
            }
        }
        return out;
    }

    // Records one frame: loading, the world posed, the scene and the HUD.
    void record(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 pixels_wide, Uint32 pixels_high) {
        speak(commands);
        view.draw(commands, color, pixels_wide, pixels_high, camera, seconds_drawn(), {}, map_loaded && !world().level.cutscene ? rings() : std::vector<ModelView::Decal>());
        const LoadFigures figures{.loaded = map_loaded && !busy_loading(), .nanoseconds = 0, .uploads = view.upload_stats()};
        overlay.draw(commands, color, pixels_wide, pixels_high, figures, view.draw_stats(), view.frame_times(), [&] {
            if (map_loaded) hud();
        });
    }

    // Where the camera starts: at the session's camera, which starts at the map's start view, but
    // as far as the options say otherwise; the first frame then sends that view to the session.
    void place_camera() {
        seen = world().level.camera.view;
        camera = orbit_of(seen, heights);
        sent = view_of(camera);
        if (options.yaw) camera.yaw_degrees = *options.yaw;
        if (options.pitch) camera.pitch_degrees = *options.pitch;
        if (options.target) camera.target = *options.target;
        if (options.distance) camera.distance = *options.distance;
    }

    // Once the map has loaded: the camera placed and the world drawn as it stands.
    void begin() {
        snapshot();
        before = after;
        sync();
        place_camera();
    }
};

// A line of a script: the simulated time it waits for, and what it does.
struct Line {
    std::int64_t ms = 0;
    std::vector<std::string> words;
    std::size_t number = 0;  // In the file, from 1.
};

// key_actions are the actions of keys.xml by key, as Play reads them.
std::vector<Line> read_script(const std::string& file, const std::map<SDL_Scancode, std::string>& key_actions) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("Cannot read " + file);
    std::vector<Line> lines;
    std::string text;
    for (std::size_t number = 1; std::getline(in, text); ++number) {
        std::istringstream words(text);
        std::string first;
        if (!(words >> first) || first.starts_with('#')) continue;
        Line line{.ms = std::llround(std::atof(first.c_str()) * 1000), .words = {}, .number = number};
        for (std::string word; words >> word;) line.words.push_back(word);
        // Once the success dialog's button continues into the next mission, or the key keys.xml binds
        // to LoadGame goes back to the quick save, times count in the game that follows.
        const auto goes_on = [&](const Line& last) {
            if (last.words == std::vector<std::string>{"button", "next"}) return true;
            const std::optional<SDL_Scancode> code = last.words.size() == 2 && last.words[0] == "key" ? scancode_of(last.words[1]) : std::nullopt;
            const auto found = code ? key_actions.find(*code) : key_actions.end();
            return found != key_actions.end() && found->second == "LoadGame";
        };
        const bool continued = !lines.empty() && goes_on(lines.back());
        if (line.words.empty() || (!lines.empty() && !continued && line.ms < lines.back().ms)) {
            throw std::runtime_error(file + ":" + std::to_string(number) + ": a time and an action, in time order");
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::optional<float> number_in(const std::string& word) {
    char* end = nullptr;
    const float value = std::strtof(word.c_str(), &end);
    if (end == word.c_str() || *end != '\0') return std::nullopt;
    return value;
}

// Drives a Play from a script, as a player's input would: each line waits for its simulated time
// and for the scene to have loaded what the world holds, then gives its input one event a frame,
// the simulation held at that time until the input and two more frames are through. A click on an
// object first centres the camera on it, as a player scrolls to it, and clicks a point that picks
// it; while the scripts hold the camera or forbid moving it, the camera stays. Lines:
//   <seconds> click <object>          left click on the object, named as `openem4 run` names objects
//   <seconds> click <x> <y>           left click on the ground at (x, y)
//   <seconds> double <object>         left double click on the object
//   <seconds> right <object>          right click on the object
//   <seconds> right <x> <y>           right click on the ground at (x, y)
//   <seconds> key <name>              presses and releases a key, named as Specs/keys.xml names
//                                     it after "Keyboard0.", such as P, NP1, PgUp or LCtrl; after
//                                     the key bound to LoadGame, the lines give times in the game
//                                     loaded
//   <seconds> down <name>             presses a key and holds it
//   <seconds> up <name>               releases a key
//   <seconds> drag <x> <y> <x> <y>    left drag from one ground point to another
//   <seconds> button <key>            left click on a HUD button: pause, speed <n>, command <name>,
//                                     equipment, fire department, police, ambulance, tec, unit <ID>,
//                                     browser up, browser down, browser close, the crew screen's
//                                     add <ID>, remove <seat>, more, fewer, send, send to and crew
//                                     close, the minimap's minimap, view <n>, show fires, show
//                                     casualties, show persons and show vehicles, objectives, or
//                                     next, which continues the campaign; the lines after it give
//                                     times in the next mission
//   <seconds> right button <key>      right click on a HUD button
//   <seconds> map <x> <y>             left click on the minimap where it shows (x, y)
//   <seconds> look <x> <y>            centres the camera on the ground at (x, y)
//   <seconds> capture <file.png>      writes the frame to a PNG
//   <seconds> size <width> <height> [<density>]
//                                     resizes the window to that many window units, with that
//                                     many pixels a unit, as a resize, a switch to fullscreen or a
//                                     move to a display of other pixel density does
// Lines starting with # are comments.
struct Script {
    Play& play;
    std::vector<Line> lines;
    std::size_t next = 0;
    std::deque<SDL_Event> input;
    int settle = 0;
    std::string capture;  // A PNG the frame is written to.
    std::optional<std::array<float, 3>> size;  // A window size and density to change to.

    std::string where(const Line& line) const { return options_file() + ":" + std::to_string(line.number) + ": "; }
    const std::string& options_file() const { return play.options.script; }

    bool due() const { return next < lines.size() && lines[next].ms <= play.world().now_ms; }
    bool busy() const { return !input.empty() || settle > 0; }
    bool done() const { return next == lines.size() && !busy(); }

    void centre(scene::Vec3 point) {
        if (!play.camera_held() && play.world().level.camera.moves) play.camera.target = point;
    }

    scene::Vec3 ground(float x, float y) const { return {x, y, game::ground_height(play.heights, x, y)}; }

    std::array<float, 2> pixel(const Line& line, scene::Vec3 point) const {
        const std::optional<std::array<float, 2>> at = scene::pixel_of(play.camera, play.width, play.height, point);
        if (!at || (*at)[0] < 0 || (*at)[1] < 0 || (*at)[0] >= play.width || (*at)[1] >= play.height) throw std::runtime_error(where(line) + "the point is out of view");
        return *at;
    }

    void click(Uint8 button, std::array<float, 2> at, Uint8 clicks = 1) {
        input.push_back(mouse_motion(at[0], at[1], 0, 0, 0));
        for (Uint8 count = 1; count <= clicks; ++count) {
            input.push_back(mouse_button(button, true, at[0], at[1], count));
            input.push_back(mouse_button(button, false, at[0], at[1], count));
        }
    }

    // A point of the view that picks the entity: its box's centre, else a point of a grid over
    // where its box shows. A right click with Ctrl held picks as a left one does.
    std::array<float, 2> point_on(const Line& line, Entity entity, Uint8 button) {
        const Drawn& entry = play.drawn[play.world().registry.get<game::Identity>(entity).spawn];
        if (entry.instance == load::none || !entry.shown) throw std::runtime_error(where(line) + "'" + line.words[1] + "' is not drawn");
        const scene::Box box = play.view.bounds(entry.instance);
        centre({(box.low[0] + box.high[0]) / 2, (box.low[1] + box.high[1]) / 2, (box.low[2] + box.high[2]) / 2});
        std::vector<std::array<float, 2>> candidates{pixel(line, play.camera.target)};
        float low[2]{1e30f, 1e30f}, high[2]{-1e30f, -1e30f};
        for (int corner = 0; corner < 8; ++corner) {
            const std::array<float, 2> at =
                pixel(line, {(corner & 1) ? box.high[0] : box.low[0], (corner & 2) ? box.high[1] : box.low[1], (corner & 4) ? box.high[2] : box.low[2]});
            for (int axis = 0; axis < 2; ++axis) {
                low[axis] = std::min(low[axis], at[axis]);
                high[axis] = std::max(high[axis], at[axis]);
            }
        }
        for (int row = 1; row < 8; ++row) {
            for (int column = 1; column < 8; ++column) candidates.push_back({low[0] + (high[0] - low[0]) * column / 8, low[1] + (high[1] - low[1]) * row / 8});
        }
        const bool picks_unit = button == SDL_BUTTON_LEFT || play.keys_held.contains(SDL_SCANCODE_LCTRL) || play.keys_held.contains(SDL_SCANCODE_RCTRL);
        for (const std::array<float, 2>& at : candidates) {
            if (play.over_hud(at[0], at[1])) continue;
            if (picks_unit && play.unit_at(at[0], at[1]) == entity) return at;
            const std::vector<Entity> under = play.entities_at(at[0], at[1]);
            if (button == SDL_BUTTON_RIGHT && !under.empty() && under.front() == entity) return at;
        }
        throw std::runtime_error(where(line) + "no point of the view picks '" + line.words[1] + "'");
    }

    // Starts the next line: its input queued, or its capture or camera move made.
    void start() {
        const Line& line = lines[next++];
        const std::vector<std::string>& words = line.words;
        const std::string& action = words[0];
        const auto coordinates = [&](std::size_t first, std::size_t count) {
            std::vector<float> values;
            for (std::size_t i = first; i < first + count; ++i) {
                const std::optional<float> value = i < words.size() ? number_in(words[i]) : std::nullopt;
                if (!value) throw std::runtime_error(where(line) + action + " takes " + std::to_string(count) + " numbers");
                values.push_back(*value);
            }
            return values;
        };
        // Where a HUD button's key starts, after "button" or "right button".
        const std::size_t key_at = action == "button" ? 1 : action == "right" && words.size() > 2 && words[1] == "button" ? 2 : 0;
        settle = 2;
        if ((action == "click" || action == "right" || action == "double") && words.size() == 2) {
            const Entity entity = play.session.find_object(words[1]);
            const Uint8 button = action == "right" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            click(button, point_on(line, entity, button), action == "double" ? 2 : 1);
        } else if ((action == "key" || action == "down" || action == "up") && words.size() == 2) {
            const std::optional<SDL_Scancode> code = scancode_of(words[1]);
            if (!code) throw std::runtime_error(where(line) + "no key is named '" + words[1] + "'");
            if (action != "up") input.push_back(key_event(*code, true));
            if (action != "down") input.push_back(key_event(*code, false));
        } else if (action == "click" || (action == "right" && key_at == 0)) {
            const std::vector<float> at = coordinates(1, 2);
            centre(ground(at[0], at[1]));
            click(action == "click" ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT, pixel(line, ground(at[0], at[1])));
        } else if (action == "drag") {
            const std::vector<float> at = coordinates(1, 4);
            centre(ground((at[0] + at[2]) / 2, (at[1] + at[3]) / 2));
            const std::array<float, 2> from = pixel(line, ground(at[0], at[1])), to = pixel(line, ground(at[2], at[3]));
            input.push_back(mouse_motion(from[0], from[1], 0, 0, 0));
            input.push_back(mouse_button(SDL_BUTTON_LEFT, true, from[0], from[1]));
            for (int step = 1; step <= 4; ++step) {
                const float x = from[0] + (to[0] - from[0]) * static_cast<float>(step) / 4, y = from[1] + (to[1] - from[1]) * static_cast<float>(step) / 4;
                input.push_back(mouse_motion(x, y, (to[0] - from[0]) / 4, (to[1] - from[1]) / 4, SDL_BUTTON_LMASK));
            }
            input.push_back(mouse_button(SDL_BUTTON_LEFT, false, to[0], to[1]));
        } else if (action == "map") {
            const std::vector<float> at = coordinates(1, 2);
            if (!play.minimap_picture) throw std::runtime_error(where(line) + "the minimap is closed");
            const std::array<float, 2> shown = play.minimap_picture->at(at[0], at[1]);
            click(SDL_BUTTON_LEFT, {shown[0] * play.width / Play::hud_width, shown[1] * play.height / Play::hud_height});
        } else if (key_at != 0 && words.size() > key_at) {
            std::string key = words[key_at];
            for (std::size_t i = key_at + 1; i < words.size(); ++i) key += " " + words[i];
            const auto found = std::ranges::find(play.hud_buttons, key, &HudButton::key);
            if (found == play.hud_buttons.end()) throw std::runtime_error(where(line) + "the HUD shows no button '" + key + "'");
            const content::UiPlaced& at = found->placed;
            click(key_at == 1 ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT, {(at.x + at.width / 2) * play.width / Play::hud_width, (at.y + at.height / 2) * play.height / Play::hud_height});
        } else if (action == "look") {
            const std::vector<float> at = coordinates(1, 2);
            centre(ground(at[0], at[1]));
        } else if (action == "capture" && words.size() == 2) {
            capture = words[1];
        } else if (action == "size" && (words.size() == 3 || words.size() == 4)) {
            const std::vector<float> at = coordinates(1, words.size() - 1);
            const float density = words.size() == 4 ? at[2] : play.density;
            if (!(at[0] >= 16 && at[0] <= 8192 && at[1] >= 16 && at[1] <= 8192 && density >= 0.5f && density <= 4)) {
                throw std::runtime_error(where(line) + "size takes 16 to 8192 units a side and 0.5 to 4 pixels a unit");
            }
            size = std::array<float, 3>{std::round(at[0]), std::round(at[1]), density};
        } else {
            throw std::runtime_error(where(line) + "unknown action '" + action + "'");
        }
    }
};

void save_png(const Gpu& gpu, std::uint32_t width, std::uint32_t height, const std::string& file,
              const std::function<void(SDL_GPUCommandBuffer*, SDL_GPUTexture*)>& draw) {
    std::vector<Uint8> pixels = gpu.render_offscreen(width, height, draw);
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32, pixels.data(), static_cast<int>(width * 4));
    require(surface, "Wrap captured pixels");
    const bool saved = SDL_SavePNG(surface, file.c_str());
    SDL_DestroySurface(surface);
    require(saved, file.c_str());
    SDL_Log("Wrote %s", file.c_str());
}

// Plays without a window, driven by the script's lines. Returns once they are through and the
// simulated time reached, or the mission has ended with no line left due; or, once the player has
// continued the campaign or loaded the quick save, with the lines not yet run.
std::vector<Line> play_script(Play& play, std::vector<Line> lines) {
    const PlayOptions& options = play.options;
    Script script{.play = play, .lines = std::move(lines), .next = 0, .input = {}, .settle = 0, .capture = {}};
    Gpu& gpu = play.gpu;
    // The window pretended: input, picking and the HUD count in its units, and its frames have
    // density times as many pixels.
    SDL_GPUTexture* target = nullptr;
    Uint32 pixels_wide = 0, pixels_high = 0;
    const auto size_window = [&](float wide, float high, float density) {
        play.width = wide;
        play.height = high;
        play.density = density;
        play.overlay.set_density(density);
        if (target) SDL_ReleaseGPUTexture(gpu.device, target);
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = pixels_wide = static_cast<Uint32>(std::lround(wide * density));
        info.height = pixels_high = static_cast<Uint32>(std::lround(high * density));
        info.layer_count_or_depth = info.num_levels = 1;
        target = SDL_CreateGPUTexture(gpu.device, &info);
        require(target, "Create frame target");
    };
    size_window(static_cast<float>(options.width), static_cast<float>(options.height), options.density);
    const std::chrono::nanoseconds interval(std::llround(1e9 / options.frames));
    const std::int64_t end = std::llround(options.seconds * 1000);
    std::size_t frames = 0;
    for (;; ++frames) {
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(gpu.device);
        require(commands, "Acquire frame command buffer");
        play.load_step(commands);
        if (play.map_loaded && !play.bound) play.begin();
        if (play.map_loaded) {
            game::World& world = play.world();
            const bool still = play.session.paused() || play.session.outcome() != game::Outcome::running ||
                               play.session.owed() >= std::chrono::milliseconds(world.step_ms);
            if (!script.busy() && script.due() && still && !play.busy_loading()) script.start();
            if (script.size) {
                size_window((*script.size)[0], (*script.size)[1], (*script.size)[2]);
                script.size.reset();
            }
            if (!script.input.empty()) {
                play.handle(script.input.front());
                script.input.pop_front();
            } else if (script.settle > 0) {
                --script.settle;
            }
            if (play.next_up || play.loaded) {
                SDL_SubmitGPUCommandBuffer(commands);
                break;
            }
            play.move_camera(static_cast<float>(std::chrono::duration<double>(interval).count()));
            // Once the mission has ended or a line paused it, time stands, and lines not yet due never are.
            const bool stands = play.session.outcome() != game::Outcome::running || play.session.paused();
            if (!script.busy() && script.capture.empty() && (script.next == script.lines.size() || (stands && !script.due())) && (world.now_ms >= end || stands)) {
                SDL_SubmitGPUCommandBuffer(commands);
                break;
            }
            const std::int64_t until = script.busy() || script.due() ? world.now_ms : script.next < script.lines.size() ? std::min(end, script.lines[script.next].ms) : end;
            play.advance(interval, until);
            play.sync();
            play.follow_camera();
            play.tell_hud();
        }
        if (!script.capture.empty()) {
            gpu.submit_frame(commands);
            save_png(gpu, pixels_wide, pixels_high, script.capture, [&](SDL_GPUCommandBuffer* capture, SDL_GPUTexture* color) {
                play.record(capture, color, pixels_wide, pixels_high);
            });
            script.capture.clear();
            continue;
        }
        play.record(commands, target, pixels_wide, pixels_high);
        gpu.submit_frame(commands);
    }
    SDL_WaitForGPUIdle(gpu.device);
    SDL_ReleaseGPUTexture(gpu.device, target);
    SDL_Log("Drew %zu frames to %s s", frames, seconds_text(play.world().now_ms).c_str());
    if (play.next_up || play.loaded) return {script.lines.begin() + static_cast<std::ptrdiff_t>(script.next), script.lines.end()};
    if (script.next < script.lines.size()) SDL_Log("%zu script lines not run: time stood at %s s", script.lines.size() - script.next, seconds_text(play.world().now_ms).c_str());
    return {};
}

std::size_t workers_of(const PlayOptions& options) {
    const unsigned threads = std::thread::hardware_concurrency();
    return options.workers > 0 ? options.workers : threads > 1 ? threads - 1 : 1;
}

content::E4mMap read_map(const PlayOptions& options, const std::string& name) {
    return content::reading(name, [&] { return content::read_e4m(content::read_file(content::find_logical(options.roots, name))); });
}

// A game set up and not yet drawn.
struct Started {
    // Route jobs run apart from loading, whose jobs wait for frames: a tick waiting for its routes
    // must not wait behind them.
    jobs::Scheduler routes;
    content::E4mMap map;
    // Replaced by the session a quick load resumes.
    std::unique_ptr<game::Session> session;

    explicit Started(const PlayOptions& options) : routes(workers_of(options)), map(read_map(options, options.map)) {
        session = std::make_unique<game::Session>(options.roots, map, options.map, &routes);
        session->load_commands();
        if (!options.mission.empty()) session->load_mission(options.mission);
        session->set_speed(options.speed);
    }
};

// Plays a started game until it is left, in the window or as its script says. menu is the main menu
// it was launched with, or null. Returns the choice that ended it, and whether a callback failed.
std::pair<MenuChoice, bool> play_started(const PlayOptions& options, Started& started, Gpu& gpu, Overlay& overlay, UiPainter& painter, Menu* menu) {
    const bool scripted = !options.script.empty();
    auto& [routes, map, session] = started;
    const SDL_GPUTextureFormat color_format = scripted ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window);
    jobs::Scheduler scheduler(workers_of(options));
    // The mission played: after a continuation, the next campaign mission's map and script, the
    // camera at its start view; after a quick load, the save's map and the view it holds, looking
    // at where that view meets the ground (chosen without evidence, probe 57).
    PlayOptions current = options;
    std::optional<ModelView> view;
    std::optional<Play> state;
    view.emplace(gpu, color_format, scheduler);
    state.emplace(current, gpu, *view, scheduler, routes, *session, map, overlay, painter);
    state->from_menu = menu != nullptr;

    // What a mission did, printed as it is left, as `run --campaign` prints each mission: without
    // a window its trace, the host functions it executed and its digest; its orders as `run` options.
    bool failed = false;
    const auto report = [&] {
        if (scripted) {
            for (const std::string& line : session->world().trace) std::printf("%s\n", line.c_str());
            for (const auto& [signature, count] : session->executed()) std::printf("executed %zu %s\n", count, signature.c_str());
            if (options.digest) {
                const std::string capture = session->capture();
                std::printf("digest %016llx of %zu bytes at %.3f s\n", static_cast<unsigned long long>(game::digest(capture)), capture.size(),
                            static_cast<double>(session->world().now_ms) / 1000);
            }
        }
        if (!menu) std::printf("replay:%s\n", state->replay.c_str());
        std::fflush(stdout);  // Before the next mission's loading logs.
        failed = failed || session->failed();
    };
    // On into the campaign mission the player continued to, its world loaded into the session as
    // `run --campaign` loads it, or into the session resumed from the quick save, whose orders
    // replay with --resume; its map drawn anew.
    const auto go_on = [&] {
        const std::optional<content::CampaignMission> next = state->next_up;
        std::optional<Play::Loaded> loaded = std::move(state->loaded);
        // The window keeps its size.
        current.width = static_cast<std::uint32_t>(state->width);
        current.height = static_cast<std::uint32_t>(state->height);
        current.density = state->density;
        report();
        SDL_WaitForGPUIdle(gpu.device);
        state.reset();
        view.reset();
        if (loaded) {
            session = std::move(loaded->session);
            map = std::move(loaded->map);
            current.map = loaded->map_name;
            current.mission.clear();
        } else {
            map = read_map(options, next->map);
            session->load_world(options.roots, map, next->map);
            session->load_commands();
            if (!next->script.empty()) session->load_mission(next->script);
            current.map = next->map;
            current.mission = next->script;
        }
        current.yaw.reset();
        current.pitch.reset();
        current.target.reset();
        current.distance.reset();
        view.emplace(gpu, color_format, scheduler);
        state.emplace(current, gpu, *view, scheduler, routes, *session, map, overlay, painter);
        state->from_menu = menu != nullptr;
        if (loaded) state->replay = " --resume " + path_text(options.quick_save.filename());
    };

    MenuChoice ended = MenuChoice::close;
    if (scripted) {
        for (std::vector<Line> lines = read_script(options.script, state->key_actions);;) {
            lines = play_script(*state, std::move(lines));
            if (!state->next_up && !state->loaded) break;
            go_on();
        }
    } else {
        const auto name_window = [&] { SDL_SetWindowTitle(gpu.window, menu ? "OpenEM4" : ("OpenEM4 - " + current.map).c_str()); };
        name_window();
        // Only a window is heard. A machine with no output to open plays without sound.
        std::optional<audio::Player> sound;
        try {
            sound.emplace(options.roots, audio::Options{.output = audio::Output::device});
            sound->load_map(map);
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Playing without sound: %s", error.what());
        }
        Uint64 last_frame = 0;
        bool briefed = !menu;  // The player went on from the loading screen, where the briefing is.
        const auto staying = [&] { return !state->next_up && !state->loaded && !state->to_menu; };
        const auto on_event = [&](const SDL_Event& event) {
            if (!briefed) {
                briefed = state->map_loaded && menu->continues(event);
                return true;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !event.key.repeat) {
                if (!menu) return false;
                const bool paused = session->paused();
                session->set_paused(true);
                if (sound) sound->pump(*session);
                ended = menu->choose(true);
                if (ended != MenuChoice::resume) return false;
                session->set_paused(paused);
                state->let_go();
                last_frame = 0;
                return true;
            }
            state->handle(event);
            return staying();
        };
        const auto draw = [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 pixels_wide, Uint32 pixels_high) {
            int wide = 0, high = 0;
            SDL_GetWindowSize(gpu.window, &wide, &high);
            state->width = static_cast<float>(std::max(wide, 1));
            state->height = static_cast<float>(std::max(high, 1));
            state->load_step(commands);
            if (state->map_loaded && briefed && !state->bound) {
                state->begin();
                if (menu && sound) sound->end_briefing();
            }
            const Uint64 now = SDL_GetTicksNS();
            if (state->bound) {
                // Ticks start with the first frame after the map has loaded, and the player went on.
                state->advance(std::chrono::nanoseconds(last_frame ? now - last_frame : 0), std::numeric_limits<std::int64_t>::max());
                state->sync();
                // A long stall, such as a window drag, must not turn into one huge step.
                if (!overlay.wants_keyboard()) state->move_camera(std::min(static_cast<float>(last_frame ? now - last_frame : 0) / 1.0e9f, 0.1f));
                state->follow_camera();
                state->tell_hud();
                last_frame = now;
                if (sound) {
                    const scene::Vec3 eye = state->camera.eye(), target = state->camera.target;
                    sound->set_listener(eye, {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]});
                    sound->pump(*session);
                    // The one sound of a door Data has: none is of one that opens.
                    for (const scene::Vec3& at : state->doors_shut) sound->play_at("mod:Audio/FX/Vehicles/CarDoorClose.wav", at);
                    sound->set_pulse(!state->watched ? audio::Pulse::silent : state->watched->dead ? audio::Pulse::flat : audio::Pulse::beating);
                }
            } else if (menu && sound) {
                // The briefing is spoken, and the mission's music plays, while the loading screen shows.
                sound->pump(*session);
            }
            if (menu && !state->bound) menu->draw_loading(commands, surface, pixels_wide, pixels_high, state->progress());
            else state->record(commands, surface, pixels_wide, pixels_high);
            return staying();
        };
        for (;;) {
            if (!gpu.present_loop(on_event, draw)) {
                ended = MenuChoice::close;
                break;
            }
            if (!state->next_up && !state->loaded) {
                if (state->to_menu) ended = MenuChoice::main_menu;
                break;
            }
            if (menu && state->next_up) {
                // The mission left is silent while the next one's video plays.
                session->set_paused(true);
                if (sound) sound->pump(*session);
                if (!menu->introduce(*state->next_up)) break;
                briefed = false;
            }
            go_on();
            name_window();
            if (sound) sound->load_map(map);
            last_frame = 0;
        }
    }
    report();
    // What the next screen draws must not wait on what this one drew.
    SDL_WaitForGPUIdle(gpu.device);
    return {ended, failed};
}
}

int play(const PlayOptions& options) {
    const bool scripted = !options.script.empty();
    Started started(options);
    Gpu gpu(scripted);
    if (!scripted && !options.vsync) gpu.present_without_vsync();
    // Its figures show on F11. Without a window it takes the script's input itself.
    Overlay overlay(gpu, scripted ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window), scripted ? nullptr : gpu.window);
    overlay.set_visible(false);
    UiPainter painter(gpu.device, options.roots);
    return play_started(options, started, gpu, overlay, painter, nullptr).second ? 1 : 0;
}

MenuChoice play(const PlayOptions& options, Menu& menu) {
    Started started(options);
    const auto [ended, failed] = play_started(options, started, menu.gpu, menu.overlay, menu.painter, &menu);
    if (failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "A script failed. `openem4 run` prints where");
    return ended;
}
