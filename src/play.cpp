#include "play.hpp"
#include "audio/player.hpp"
#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/collision.hpp"
#include "game/navigation.hpp"
#include "game/session.hpp"
#include "gpu.hpp"
#include "hud.hpp"
#include "imgui.h"
#include "jobs/scheduler.hpp"
#include "loader.hpp"
#include "model_view.hpp"
#include "overlay.hpp"
#include "scene/pick.hpp"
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
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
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
    scene::Mat4 posed;         // As last drawn.
    bool shown = false, posed_once = false;
};

scene::Mat4 turned(float radians) {
    scene::Mat4 turn;
    turn.at(0, 0) = turn.at(1, 1) = std::cos(radians);
    turn.at(1, 0) = std::sin(radians);
    turn.at(0, 1) = -turn.at(1, 0);
    return turn;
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

SDL_Event mouse_button(Uint8 button, bool down, float x, float y) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = button;
    event.button.down = down;
    event.button.clicks = 1;
    event.button.x = x;
    event.button.y = y;
    return event;
}

// The session, the scene drawn from it and the player's input.
struct Play {
    const PlayOptions& options;
    Gpu& gpu;
    ModelView& view;
    jobs::Scheduler& scheduler;
    game::Session& session;
    const content::E4mMap& map;
    Overlay& overlay;
    UiPainter& painter;
    const game::Heights heights{map.height_columns, map.height_rows, map.heights};

    // Loading: the map, then the prototypes of objects the world makes, a load at a time.
    load::Queue queue{decoded_limit};
    std::optional<load::SceneLoad> loader;
    std::vector<SDL_GPUTextureFormat> sampled;
    bool map_loaded = false, bound = false;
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

    // The view and input, in window units.
    scene::OrbitCamera camera;
    float width = 1, height = 1;
    struct Press {
        Uint8 button;
        float x, y;
        bool dragged;
    };
    std::optional<Press> press;
    float mouse_x = 0, mouse_y = 0;
    scene::ScrollSource scroll;
    // A command or unit chosen in the panel, waiting for the left click that gives its target.
    std::string aim_command, aim_unit;
    bool selecting = false;  // A selection is ordered for the next tick boundary.
    std::string message;
    std::string replay;  // The --run options of every order given.
    // The panel's buttons as last drawn, by key, and the panel's own rectangle.
    std::map<std::string, std::array<float, 4>> buttons;
    std::array<float, 4> panel_rect{};

    Play(const PlayOptions& options, Gpu& gpu, ModelView& view, jobs::Scheduler& scheduler, game::Session& session, const content::E4mMap& map,
         Overlay& overlay, UiPainter& painter)
        : options(options), gpu(gpu), view(view), scheduler(scheduler), session(session), map(map), overlay(overlay), painter(painter) {
        for (const SDL_GPUTextureFormat format : {SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM}) {
            if (SDL_GPUTextureSupportsFormat(gpu.device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) sampled.push_back(format);
        }
        map_instances.assign(map.objects.size(), load::none);
        for (std::size_t i = 0; i < map.objects.size(); ++i) object_of_id.emplace(map.objects[i].id, i);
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

    // One frame's share of loading, recorded on commands before anything else.
    void load_step(SDL_GPUCommandBuffer* commands) {
        if (!loader && !wanted.empty()) {
            loading = std::exchange(wanted, {});
            loading_models = 0;
            start_load({.prototype = {}, .map = {}, .roots = options.roots, .animation = {}, .sampled = sampled, .prototypes = loading, .first = view.numbers()});
        }
        if (!loader) return;
        scene::upload_within(queue, upload_budget, [] { return SDL_GetTicksNS(); }, [&](load::Item item) {
            if (const auto* place = std::get_if<load::Place>(&item)) {
                const std::size_t object = place->object, model = place->model;
                const std::size_t instance = view.apply(std::move(item));
                if (object == load::none) return;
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
        for (;;) {
            const std::int64_t before_tick = state.now_ms;
            session.frame(elapsed, std::min(until, state.now_ms + state.step_ms));
            elapsed = {};
            if (state.now_ms == before_tick) return;
            snapshot();
            selecting = false;
        }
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
        entry.instance = view.apply(load::Place{.model = model->second, .world_from_model = {}, .ground = false, .object = load::none});
        entry.settled = true;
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
                    if (owner.size() <= entry.instance) owner.resize(entry.instance + 1, std::numeric_limits<std::uint64_t>::max());
                    owner[entry.instance] = identity.spawn;
                    bound_spawns.push_back(identity.spawn);
                }
            }
            if (entry.instance == load::none) continue;
            const Pose pose = pose_drawn(entity, identity.spawn, t);
            scene::Mat4 placed = entry.placement;
            if (pose.heading) placed = turned(*pose.heading - entry.placed_heading) * placed;
            for (int axis = 0; axis < 3; ++axis) placed.at(axis, 3) = pose.at[axis];
            const bool shown = !state.registry.all_of<game::Hidden>(entity) && !state.registry.all_of<game::Inside>(entity);
            if (entry.posed_once && shown == entry.shown && placed.m == entry.posed.m) continue;
            view.pose(entry.instance, placed, shown);
            entry.posed = placed;
            entry.shown = shown;
            entry.posed_once = true;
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

    // The object under a point of the view: of those with a part the point's ray enters, the
    // smallest, as scene::smallest_box chooses.
    std::optional<Entity> entity_at(float x, float y) {
        const scene::Ray ray = scene::pixel_ray(camera, width, height, x, y);
        std::vector<Entity> entities;
        std::vector<scene::Box> boxes;
        for (const std::size_t instance : view.pick(ray)) {
            if (instance >= owner.size() || owner[instance] == std::numeric_limits<std::uint64_t>::max()) continue;
            const Entity entity = drawn[owner[instance]].entity;
            if (!game::alive(world(), entity)) continue;
            entities.push_back(entity);
            boxes.push_back(view.bounds(instance));
        }
        const std::optional<std::size_t> smallest = scene::smallest_box(ray, boxes);
        if (!smallest) return std::nullopt;
        return entities[*smallest];
    }

    std::optional<scene::Vec3> ground_at(float x, float y) {
        return scene::ground_hit(scene::pixel_ray(camera, width, height, x, y), [&](float gx, float gy) { return game::ground_height(heights, gx, gy); },
                                 camera.distance * 20);
    }

    std::string name_of(Entity entity) { return "#" + std::to_string(world().registry.get<game::Identity>(entity).map_id); }

    // Gives an order for the next tick boundary, which the window's clicks fall on, as the
    // simulation next runs there: when the original applies a click within its step is not
    // known. Logged as the --run option that gives it; a refusal is shown in the panel.
    template <typename Give>
    void order(const std::string& option, Give&& give) {
        const game::World& state = world();
        const std::int64_t due = state.now_ms + state.step_ms;
        const std::string text = option.substr(0, option.find(' ')) + " " + seconds_text(due) + option.substr(option.find(' '));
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

    void select(const std::vector<std::string>& names) {
        std::string list;
        for (const std::string& name : names) list += (list.empty() ? "" : ",") + name;
        order("--select " + in_quotes(names.empty() ? "none" : list), [&](std::int64_t due) { session.select(names, due); });
        selecting = true;
    }

    // A left click: the target of the command or call chosen in the panel, or else a selection.
    // A click on what cannot be selected, or on the ground, empties the selection (chosen without
    // evidence; the manual says how to select, not what an empty click does).
    void left_click(float x, float y) {
        const std::optional<Entity> picked = entity_at(x, y);
        if (!aim_command.empty()) {
            const std::string command = std::exchange(aim_command, {});
            if (picked) {
                const std::string target = name_of(*picked);
                order("--issue " + in_quotes(command) + " 'selection' " + in_quotes(target),
                      [&](std::int64_t due) { session.issue(command, "selection", target, due); });
            } else if (const std::optional<scene::Vec3> ground = ground_at(x, y)) {
                order("--issue " + in_quotes(command) + " 'selection' " + float_text((*ground)[0]) + " " + float_text((*ground)[1]),
                      [&](std::int64_t due) { session.issue(command, "selection", (*ground)[0], (*ground)[1], due); });
            }
            return;
        }
        if (!aim_unit.empty()) {
            const std::string unit = std::exchange(aim_unit, {});
            if (const std::optional<scene::Vec3> ground = ground_at(x, y)) {
                order("--call " + in_quotes(unit) + " " + float_text((*ground)[0]) + " " + float_text((*ground)[1]),
                      [&](std::int64_t due) { session.call(unit, (*ground)[0], (*ground)[1], due); });
            }
            return;
        }
        if (picked && game::select_refusal(world(), *picked).empty()) select({name_of(*picked)});
        else if (!world().selection.empty() || selecting) select({});
    }

    // A right click: cancels a choice in the panel, or orders the selection to the ground point
    // with the installed MoveTo, whatever stands there (chosen without evidence: the original's
    // right click on an object may give another command).
    void right_click(float x, float y) {
        if (!aim_command.empty() || !aim_unit.empty()) {
            aim_command.clear();
            aim_unit.clear();
            return;
        }
        if (world().selection.empty() && !selecting) return;
        if (const std::optional<scene::Vec3> ground = ground_at(x, y)) {
            order("--issue 'MoveTo' 'selection' " + float_text((*ground)[0]) + " " + float_text((*ground)[1]),
                  [&](std::int64_t due) { session.issue("MoveTo", "selection", (*ground)[0], (*ground)[1], due); });
        }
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
        std::vector<std::string> names;
        for (const Entity entity : world().spawned) {
            const game::Kind kind = world().registry.get<game::Identity>(entity).kind;
            if ((kind != game::Kind::person && kind != game::Kind::vehicle) || !game::select_refusal(world(), entity).empty()) continue;
            const std::optional<std::array<float, 2>> at = shown_at(entity);
            if (at && (*at)[0] >= std::min(x0, x1) && (*at)[0] <= std::max(x0, x1) && (*at)[1] >= std::min(y0, y1) && (*at)[1] <= std::max(y0, y1)) {
                names.push_back(name_of(entity));
            }
        }
        if (!names.empty() || !world().selection.empty() || selecting) select(names);
    }

    void handle(const SDL_Event& event) {
        const bool taken = overlay.take(event);
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            mouse_x = event.motion.x;
            mouse_y = event.motion.y;
        }
        if (taken) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) press.reset();
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !press) {
            press = Press{.button = event.button.button, .x = event.button.x, .y = event.button.y, .dragged = false};
        } else if (event.type == SDL_EVENT_MOUSE_MOTION && press) {
            if (std::hypot(event.motion.x - press->x, event.motion.y - press->y) > click_slop) press->dragged = true;
            if (press->button == SDL_BUTTON_MIDDLE) camera.orbit(-event.motion.xrel * 0.4f, event.motion.yrel * 0.4f);
            if (press->button == SDL_BUTTON_RIGHT && press->dragged) camera.pan(event.motion.xrel, event.motion.yrel, height);
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && press && event.button.button == press->button) {
            const Press released = *press;
            press.reset();
            if (released.button == SDL_BUTTON_LEFT && released.dragged) frame_select(released.x, released.y, event.button.x, event.button.y);
            else if (released.button == SDL_BUTTON_LEFT) left_click(event.button.x, event.button.y);
            else if (released.button == SDL_BUTTON_RIGHT && !released.dragged) right_click(event.button.x, event.button.y);
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL && scroll.from_trackpad(event.wheel.x, event.wheel.y, event.wheel.timestamp)) {
            // As the viewer: the ground follows two fingers, and with Alt held the view orbits.
            if (SDL_GetModState() & SDL_KMOD_ALT) camera.orbit(event.wheel.x * 4, event.wheel.y * 4);
            else camera.pan(-event.wheel.x * 10, event.wheel.y * 10, height);
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.y != 0) {
            camera.zoom(std::pow(0.9f, event.wheel.y));
        } else if (event.type == SDL_EVENT_PINCH_UPDATE && event.pinch.scale > 0) {
            camera.zoom(1 / event.pinch.scale);
        }
    }

    // A button of the panel, recorded under key for a scripted run.
    bool button(const std::string& label, const std::string& key) {
        const bool pressed = ImGui::Button((label + "##" + key).c_str());
        const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
        buttons[key] = {low.x, low.y, high.x, high.y};
        return pressed;
    }

    // Lays the next button after the last on its row if it fits within the panel.
    void flow(const std::string& label, bool first) {
        const ImGuiStyle& style = ImGui::GetStyle();
        // The cursor stands at the start of the line after the last button.
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (!first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + ImGui::CalcTextSize(label.c_str()).x + 2 * style.FramePadding.x <= right) ImGui::SameLine();
    }

    // The mission's objectives by their game strings, in the font ingame_defs.xml's defFont names
    // with its spacing of -60 tenths of a unit, open ones white and accomplished ones green, the
    // colours basewindow.xml defines for them. Drawn at the top left until the objectives window is.
    void objectives() {
        const UiPainter::Font* font = painter.font("base:Fonts/arial_8_bold");
        if (!font) return;
        ImDrawList& list = *ImGui::GetBackgroundDrawList();
        float y = 8;
        for (const game::Objective& objective : world().level.objectives) {
            const std::string* text = session.strings().find(objective.name);
            for (const std::string& line : UiPainter::lines(*font, text ? *text : objective.name, -6, 400)) {
                UiPainter::draw_text(list, *font, line, {8, y}, objective.accomplished ? IM_COL32(0x50, 0xFF, 0x50, 0xFF) : IM_COL32_WHITE, -6);
                y += font->height;
            }
        }
    }

    // A stopgap list of orders until the HUD is built from the game's own UI files: the time, pause
    // and speed, the selection, the commands of the first object selected and the units that can
    // be called. Drawn every frame inside the overlay's Dear ImGui frame.
    void panel() {
        game::World& state = world();
        buttons.clear();
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos({io.DisplaySize.x - 8, 8}, ImGuiCond_Always, {1, 0});
        ImGui::SetNextWindowSizeConstraints({300, 0}, {300, io.DisplaySize.y - 16});
        ImGui::SetNextWindowBgAlpha(0.75f);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("Play", nullptr, flags)) {
            const std::int64_t seconds = state.now_ms / 1000;
            ImGui::Text("%lld:%02lld  speed %d  money %lld%s", static_cast<long long>(seconds / 60), static_cast<long long>(seconds % 60), session.speed(),
                        static_cast<long long>(state.money), session.paused() ? "  paused" : "");
            if (button(session.paused() ? "Resume" : "Pause", "pause")) session.set_paused(!session.paused());
            for (const int speed : {1, 2, 4}) {
                ImGui::SameLine();
                if (button("x" + std::to_string(speed), "speed " + std::to_string(speed))) session.set_speed(speed);
            }
            ImGui::Separator();
            if (state.selection.empty()) ImGui::TextUnformatted("Nothing selected");
            for (std::size_t i = 0; i < state.selection.size() && i < 6; ++i) ImGui::TextUnformatted(game::label(state, state.selection[i]).c_str());
            if (state.selection.size() > 6) ImGui::Text("and %zu more", state.selection.size() - 6);
            if (!state.selection.empty()) {
                if (const game::Commands* held = state.registry.try_get<game::Commands>(state.selection.front())) {
                    for (std::size_t i = 0; i < held->names.size(); ++i) {
                        const std::string& name = held->names[i];
                        flow(name, i == 0);
                        if (button(name, "command " + name)) {
                            aim_command = name;
                            aim_unit.clear();
                        }
                    }
                }
            }
            ImGui::Separator();
            ImGui::TextUnformatted("Call");
            const std::vector<std::pair<std::string, std::int32_t>> offers = session.offers();
            for (std::size_t i = 0; i < offers.size(); ++i) {
                const std::string label = offers[i].first + " " + std::to_string(offers[i].second);
                flow(label, i == 0);
                if (button(label, "unit " + offers[i].first)) {
                    aim_unit = offers[i].first;
                    aim_command.clear();
                }
            }
            if (!aim_command.empty()) ImGui::Text("Click the target of %s", aim_command.c_str());
            if (!aim_unit.empty()) ImGui::Text("Click where %s goes", aim_unit.c_str());
            if (!message.empty()) ImGui::TextWrapped("%s", message.c_str());
            const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
            panel_rect = {at.x, at.y, at.x + size.x, at.y + size.y};
        }
        ImGui::End();
        objectives();

        if (session.outcome() != game::Outcome::running) {
            ImGui::SetNextWindowPos({io.DisplaySize.x / 2, io.DisplaySize.y / 3}, ImGuiCond_Always, {0.5f, 0.5f});
            if (ImGui::Begin("Outcome", nullptr, flags)) {
                ImGui::Text("Mission %s at %s s", session.outcome() == game::Outcome::succeeded ? "succeeded" : "failed", seconds_text(state.now_ms).c_str());
            }
            ImGui::End();
        }

        // The selection framed, and the frame being dragged.
        ImDrawList* marks = ImGui::GetForegroundDrawList();
        for (const Entity entity : state.selection) {
            const Drawn& entry = drawn[state.registry.get<game::Identity>(entity).spawn];
            if (entry.instance == load::none || !entry.shown) continue;
            const scene::Box box = view.bounds(entry.instance);
            float low[2]{1e30f, 1e30f}, high[2]{-1e30f, -1e30f};
            bool behind = box.empty();
            for (int corner = 0; corner < 8 && !behind; ++corner) {
                const std::optional<std::array<float, 2>> at = scene::pixel_of(
                    camera, width, height, {(corner & 1) ? box.high[0] : box.low[0], (corner & 2) ? box.high[1] : box.low[1], (corner & 4) ? box.high[2] : box.low[2]});
                behind = !at;
                for (int axis = 0; at && axis < 2; ++axis) {
                    low[axis] = std::min(low[axis], (*at)[axis]);
                    high[axis] = std::max(high[axis], (*at)[axis]);
                }
            }
            if (!behind) marks->AddRect({low[0], low[1]}, {high[0], high[1]}, IM_COL32(80, 255, 80, 255));
        }
        if (press && press->button == SDL_BUTTON_LEFT && press->dragged) marks->AddRect({press->x, press->y}, {mouse_x, mouse_y}, IM_COL32(255, 255, 255, 255));
    }

    // Records one frame: loading, the world posed, the scene and the panel.
    void record(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 pixels_wide, Uint32 pixels_high) {
        const game::World& state = world();
        const float seconds = static_cast<float>(static_cast<double>(state.now_ms) / 1000 + between() * static_cast<double>(state.step_ms) / 1000);
        view.draw(commands, color, pixels_wide, pixels_high, camera, seconds, {});
        const LoadFigures figures{.loaded = map_loaded && !busy_loading(), .nanoseconds = 0, .uploads = view.upload_stats()};
        overlay.draw(commands, color, pixels_wide, pixels_high, figures, view.draw_stats(), view.frame_times(), [&] {
            if (map_loaded) panel();
        });
    }

    // Where the camera starts: as the options say; else over the persons and vehicles the player
    // may select, else over the map's triggers, which mark where its mission happens, else over the
    // whole scene.
    void place_camera() {
        camera = view.framing_camera();
        std::vector<scene::Vec3> points;
        for (const Entity entity : world().spawned) {
            if (world().registry.all_of<game::Selectable>(entity)) points.push_back(world().registry.get<game::Position>(entity).value);
        }
        for (std::size_t i = 0; points.empty() && i < world().triggers.size(); ++i) {
            for (const auto& [x, y] : world().triggers[i].outline) points.push_back({x, y, game::ground_height(heights, x, y)});
        }
        if (!points.empty()) {
            camera.target = {};
            for (const scene::Vec3& point : points) {
                for (int axis = 0; axis < 3; ++axis) camera.target[axis] += point[axis] / static_cast<float>(points.size());
            }
            camera.distance = 3000;
        }
        camera.yaw_degrees = options.yaw;
        camera.pitch_degrees = options.pitch;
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

std::vector<Line> read_script(const std::string& file) {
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
        if (line.words.empty() || (!lines.empty() && line.ms < lines.back().ms)) throw std::runtime_error(file + ":" + std::to_string(number) + ": a time and an action, in time order");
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
// it. Lines:
//   <seconds> click <object>          left click on the object, named as --run names objects
//   <seconds> click <x> <y>           left click on the ground at (x, y)
//   <seconds> right <x> <y>           right click on the ground at (x, y)
//   <seconds> drag <x> <y> <x> <y>    left drag from one ground point to another
//   <seconds> button <key>            left click on a panel button: pause, speed <n>, command <name>
//                                     or unit <ID>
//   <seconds> look <x> <y>            centres the camera on the ground at (x, y)
//   <seconds> capture <file.png>      writes the frame to a PNG
// Lines starting with # are comments.
struct Script {
    Play& play;
    std::vector<Line> lines;
    std::size_t next = 0;
    std::deque<SDL_Event> input;
    int settle = 0;
    std::string capture;  // A PNG the frame is written to.

    std::string where(const Line& line) const { return options_file() + ":" + std::to_string(line.number) + ": "; }
    const std::string& options_file() const { return play.options.script; }

    bool due() const { return next < lines.size() && lines[next].ms <= play.world().now_ms; }
    bool busy() const { return !input.empty() || settle > 0; }
    bool done() const { return next == lines.size() && !busy(); }

    void centre(scene::Vec3 point) { play.camera.target = point; }

    scene::Vec3 ground(float x, float y) const { return {x, y, game::ground_height(play.heights, x, y)}; }

    std::array<float, 2> pixel(const Line& line, scene::Vec3 point) const {
        const std::optional<std::array<float, 2>> at = scene::pixel_of(play.camera, play.width, play.height, point);
        if (!at || (*at)[0] < 0 || (*at)[1] < 0 || (*at)[0] >= play.width || (*at)[1] >= play.height) throw std::runtime_error(where(line) + "the point is out of view");
        return *at;
    }

    void click(Uint8 button, std::array<float, 2> at) {
        input.push_back(mouse_motion(at[0], at[1], 0, 0, 0));
        input.push_back(mouse_button(button, true, at[0], at[1]));
        input.push_back(mouse_button(button, false, at[0], at[1]));
    }

    bool over_panel(std::array<float, 2> at) const {
        const std::array<float, 4>& rect = play.panel_rect;
        return at[0] >= rect[0] && at[0] <= rect[2] && at[1] >= rect[1] && at[1] <= rect[3];
    }

    // A point of the view that picks the entity: its box's centre, else a point of a grid over
    // where its box shows.
    std::array<float, 2> point_on(const Line& line, Entity entity) {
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
        for (const std::array<float, 2>& at : candidates) {
            if (!over_panel(at) && play.entity_at(at[0], at[1]) == entity) return at;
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
        settle = 2;
        if (action == "click" && words.size() == 2) {
            const Entity entity = play.session.find_object(words[1]);
            click(SDL_BUTTON_LEFT, point_on(line, entity));
        } else if (action == "click" || action == "right") {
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
        } else if (action == "button" && words.size() >= 2) {
            std::string key = words[1];
            for (std::size_t i = 2; i < words.size(); ++i) key += " " + words[i];
            const auto found = play.buttons.find(key);
            if (found == play.buttons.end()) throw std::runtime_error(where(line) + "the panel shows no button '" + key + "'");
            const std::array<float, 4>& rect = found->second;
            click(SDL_BUTTON_LEFT, {(rect[0] + rect[2]) / 2, (rect[1] + rect[3]) / 2});
        } else if (action == "look") {
            const std::vector<float> at = coordinates(1, 2);
            centre(ground(at[0], at[1]));
        } else if (action == "capture" && words.size() == 2) {
            capture = words[1];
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

// Plays without a window, driven by the script. Returns once the script is through and the
// simulated time reached, or the mission has ended with no line left due.
void play_script(Play& play) {
    const PlayOptions& options = play.options;
    Script script{.play = play, .lines = read_script(options.script), .next = 0, .input = {}, .settle = 0, .capture = {}};
    Gpu& gpu = play.gpu;
    play.width = static_cast<float>(options.width);
    play.height = static_cast<float>(options.height);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = options.width;
    info.height = options.height;
    info.layer_count_or_depth = info.num_levels = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(gpu.device, &info);
    require(target, "Create frame target");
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
            if (!script.input.empty()) {
                play.handle(script.input.front());
                script.input.pop_front();
            } else if (script.settle > 0) {
                --script.settle;
            }
            // Once the mission has ended or a line paused it, time stands, and lines not yet due never are.
            const bool stands = play.session.outcome() != game::Outcome::running || play.session.paused();
            if (!script.busy() && script.capture.empty() && (script.next == script.lines.size() || (stands && !script.due())) && (world.now_ms >= end || stands)) {
                SDL_SubmitGPUCommandBuffer(commands);
                break;
            }
            const std::int64_t until = script.busy() || script.due() ? world.now_ms : script.next < script.lines.size() ? std::min(end, script.lines[script.next].ms) : end;
            play.advance(interval, until);
            play.sync();
        }
        if (!script.capture.empty()) {
            gpu.submit_frame(commands);
            save_png(gpu, options.width, options.height, script.capture, [&](SDL_GPUCommandBuffer* capture, SDL_GPUTexture* color) {
                play.record(capture, color, options.width, options.height);
            });
            script.capture.clear();
            continue;
        }
        play.record(commands, target, options.width, options.height);
        gpu.submit_frame(commands);
    }
    SDL_WaitForGPUIdle(gpu.device);
    SDL_ReleaseGPUTexture(gpu.device, target);
    if (script.next < script.lines.size()) SDL_Log("%zu script lines not run: time stood at %s s", script.lines.size() - script.next, seconds_text(play.world().now_ms).c_str());
    SDL_Log("Drew %zu frames to %s s", frames, seconds_text(play.world().now_ms).c_str());
}
}

int play(const PlayOptions& options) {
    const bool scripted = !options.script.empty();
    const content::E4mMap map =
        content::reading(options.map, [&] { return content::read_e4m(content::read_file(content::find_logical(options.roots, options.map))); });
    const unsigned threads = std::thread::hardware_concurrency();
    const std::size_t workers = options.workers > 0 ? options.workers : threads > 1 ? threads - 1 : 1;
    // Route jobs run apart from loading, whose jobs wait for frames: a tick waiting for its routes
    // must not wait behind them.
    jobs::Scheduler routes(workers);
    game::Session session(options.roots, map, options.map, &routes);
    session.load_commands();
    if (!options.mission.empty()) session.load_mission(options.mission);
    session.set_speed(options.speed);

    Gpu gpu(scripted);
    if (!scripted && !options.vsync) gpu.present_without_vsync();
    const SDL_GPUTextureFormat color_format = scripted ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window);
    jobs::Scheduler scheduler(workers);
    ModelView view(gpu, color_format, scheduler);
    // Its figures show on F1. Without a window it takes the script's input itself.
    Overlay overlay(gpu, color_format, scripted ? nullptr : gpu.window);
    overlay.set_visible(false);
    UiPainter painter(gpu.device, options.roots);
    Play state(options, gpu, view, scheduler, session, map, overlay, painter);

    if (scripted) {
        play_script(state);
        for (const std::string& line : session.world().trace) std::printf("%s\n", line.c_str());
        for (const auto& [signature, count] : session.executed()) std::printf("executed %zu %s\n", count, signature.c_str());
        if (options.digest) {
            const std::string capture = session.capture();
            std::printf("digest %016llx of %zu bytes at %.3f s\n", static_cast<unsigned long long>(game::digest(capture)), capture.size(),
                        static_cast<double>(session.world().now_ms) / 1000);
        }
    } else {
        SDL_SetWindowTitle(gpu.window, ("OpenEM4 - " + options.map).c_str());
        // Only a window is heard. A machine with no output to open plays without sound.
        std::optional<audio::Player> sound;
        try {
            sound.emplace(options.roots, audio::Options{.output = audio::Output::device});
            sound->load_map(map);
        } catch (const std::runtime_error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Playing without sound: %s", error.what());
        }
        Uint64 last_frame = 0;
        gpu.present_loop([&](const SDL_Event& event) { state.handle(event); },
                         [&](SDL_GPUCommandBuffer* commands, SDL_GPUTexture* surface, Uint32 pixels_wide, Uint32 pixels_high) {
                             int wide = 0, high = 0;
                             SDL_GetWindowSize(gpu.window, &wide, &high);
                             state.width = static_cast<float>(std::max(wide, 1));
                             state.height = static_cast<float>(std::max(high, 1));
                             state.load_step(commands);
                             if (state.map_loaded && !state.bound) state.begin();
                             const Uint64 now = SDL_GetTicksNS();
                             if (state.bound) {
                                 // Ticks start with the first frame after the map has loaded.
                                 state.advance(std::chrono::nanoseconds(last_frame ? now - last_frame : 0), std::numeric_limits<std::int64_t>::max());
                                 state.sync();
                                 // A long stall, such as a window drag, must not turn into one huge step.
                                 if (!overlay.wants_keyboard()) move_with_keys(state.camera, std::min(static_cast<float>(last_frame ? now - last_frame : 0) / 1.0e9f, 0.1f));
                                 last_frame = now;
                                 if (sound) {
                                     const scene::Vec3 eye = state.camera.eye(), target = state.camera.target;
                                     sound->set_listener(eye, {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]});
                                     sound->pump(session);
                                 }
                             }
                             state.record(commands, surface, pixels_wide, pixels_high);
                         });
    }
    std::printf("replay:%s\n", state.replay.c_str());
    return session.failed() ? 1 : 0;
}
