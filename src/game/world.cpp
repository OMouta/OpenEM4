#include "game/world.hpp"
#include "game/gangster.hpp"
#include "game/walk.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace game {
namespace {
std::string seconds(std::int64_t ms) {
    char text[32];
    std::snprintf(text, sizeof text, "%lld.%03lld", static_cast<long long>(ms / 1000), static_cast<long long>(ms % 1000));
    return text;
}
}

Saved keep(const Registry& registry, Entity entity) {
    Saved saved{registry.get<Identity>(entity), registry.get<Position>(entity), {}, {}, {}, {}, registry.all_of<Selectable>(entity), {}};
    if (const auto* commands = registry.try_get<Commands>(entity)) saved.commands = *commands;
    if (const auto* actions = registry.try_get<Actions>(entity)) saved.actions = *actions;
    if (const auto* cabin = registry.try_get<Cabin>(entity)) saved.cabin = *cabin;
    if (const auto* inside = registry.try_get<Inside>(entity)) saved.inside = *inside;
    if (const auto* traits = registry.try_get<Traits>(entity)) saved.traits = *traits;
    if (const auto* armed = registry.try_get<Armed>(entity)) saved.armed = *armed;
    if (const auto* flags = registry.try_get<Flags>(entity)) saved.flags = *flags;
    if (const auto* holding = registry.try_get<Holding>(entity)) saved.holding = *holding;
    if (const auto* held = registry.try_get<Held>(entity)) saved.held = *held;
    if (const auto* fire = registry.try_get<Fire>(entity)) saved.fire = *fire;
    if (const auto* heat = registry.try_get<Heat>(entity)) saved.heat = *heat;
    if (const auto* hose = registry.try_get<Hose>(entity)) saved.hose = *hose;
    saved.hidden = registry.all_of<Hidden>(entity);
    if (const auto* faces = registry.try_get<Faces>(entity)) saved.faces = *faces;
    saved.highlighted = registry.all_of<Highlighted>(entity);
    saved.unplaced = registry.all_of<Unplaced>(entity);
    if (const auto* blocking = registry.try_get<Blocking>(entity)) saved.blocking = *blocking;
    if (const auto* pulling = registry.try_get<Pulling>(entity)) saved.pulling = *pulling;
    if (const auto* pulled = registry.try_get<Pulled>(entity)) saved.pulled = *pulled;
    if (const auto* escape = registry.try_get<EscapePath>(entity)) saved.escape = *escape;
    if (const auto* path = registry.try_get<PathFollow>(entity)) saved.path = *path;
    if (const auto* falling = registry.try_get<Falling>(entity)) saved.falling = *falling;
    if (const auto* settings = registry.try_get<BodySettings>(entity)) saved.body_settings = *settings;
    if (const auto* train = registry.try_get<Train>(entity)) saved.train = *train;
    if (const auto* coupled = registry.try_get<Coupled>(entity)) saved.coupled = *coupled;
    if (const auto* emission = registry.try_get<Emission>(entity)) saved.emission = *emission;
    if (const auto* doors = registry.try_get<OpenDoors>(entity)) saved.doors = *doors;
    if (const auto* user_data = registry.try_get<UserData>(entity)) saved.user_data = *user_data;
    if (const auto* speed = registry.try_get<OwnSpeed>(entity)) saved.own_speed = *speed;
    if (const auto* lights = registry.try_get<Lights>(entity)) saved.lights = *lights;
    if (const auto* animated = registry.try_get<Animated>(entity)) saved.animated = *animated;
    return saved;
}

void put_back(Registry& registry, Entity entity, Saved saved) {
    registry.emplace_or_replace<Identity>(entity, std::move(saved.identity));
    registry.emplace_or_replace<Position>(entity, saved.position);
    if (saved.commands) registry.emplace_or_replace<Commands>(entity, std::move(*saved.commands));
    else registry.remove<Commands>(entity);
    if (saved.actions) registry.emplace_or_replace<Actions>(entity, std::move(*saved.actions));
    else registry.remove<Actions>(entity);
    if (saved.cabin) registry.emplace_or_replace<Cabin>(entity, std::move(*saved.cabin));
    else registry.remove<Cabin>(entity);
    if (saved.inside) registry.emplace_or_replace<Inside>(entity, *saved.inside);
    else registry.remove<Inside>(entity);
    if (saved.selectable) registry.emplace_or_replace<Selectable>(entity);
    else registry.remove<Selectable>(entity);
    if (saved.traits) registry.emplace_or_replace<Traits>(entity, *saved.traits);
    else registry.remove<Traits>(entity);
    if (saved.armed) registry.emplace_or_replace<Armed>(entity, *saved.armed);
    else registry.remove<Armed>(entity);
    if (saved.flags) registry.emplace_or_replace<Flags>(entity, *saved.flags);
    else registry.remove<Flags>(entity);
    if (saved.holding) registry.emplace_or_replace<Holding>(entity, *saved.holding);
    else registry.remove<Holding>(entity);
    if (saved.held) registry.emplace_or_replace<Held>(entity, *saved.held);
    else registry.remove<Held>(entity);
    if (saved.fire) registry.emplace_or_replace<Fire>(entity, std::move(*saved.fire));
    else registry.remove<Fire>(entity);
    if (saved.heat) registry.emplace_or_replace<Heat>(entity, *saved.heat);
    else registry.remove<Heat>(entity);
    if (saved.hose) registry.emplace_or_replace<Hose>(entity, *saved.hose);
    else registry.remove<Hose>(entity);
    if (saved.hidden) registry.emplace_or_replace<Hidden>(entity);
    else registry.remove<Hidden>(entity);
    if (saved.faces) registry.emplace_or_replace<Faces>(entity, *saved.faces);
    else registry.remove<Faces>(entity);
    if (saved.highlighted) registry.emplace_or_replace<Highlighted>(entity);
    else registry.remove<Highlighted>(entity);
    if (saved.unplaced) registry.emplace_or_replace<Unplaced>(entity);
    else registry.remove<Unplaced>(entity);
    if (saved.blocking) registry.emplace_or_replace<Blocking>(entity, *saved.blocking);
    else registry.remove<Blocking>(entity);
    if (saved.pulling) registry.emplace_or_replace<Pulling>(entity, *saved.pulling);
    else registry.remove<Pulling>(entity);
    if (saved.pulled) registry.emplace_or_replace<Pulled>(entity, *saved.pulled);
    else registry.remove<Pulled>(entity);
    if (saved.escape) registry.emplace_or_replace<EscapePath>(entity, *saved.escape);
    else registry.remove<EscapePath>(entity);
    if (saved.path) registry.emplace_or_replace<PathFollow>(entity, *saved.path);
    else registry.remove<PathFollow>(entity);
    if (saved.falling) registry.emplace_or_replace<Falling>(entity, *saved.falling);
    else registry.remove<Falling>(entity);
    if (saved.body_settings) registry.emplace_or_replace<BodySettings>(entity, *saved.body_settings);
    else registry.remove<BodySettings>(entity);
    if (saved.train) registry.emplace_or_replace<Train>(entity, std::move(*saved.train));
    else registry.remove<Train>(entity);
    if (saved.coupled) registry.emplace_or_replace<Coupled>(entity, *saved.coupled);
    else registry.remove<Coupled>(entity);
    if (saved.emission) registry.emplace_or_replace<Emission>(entity, *saved.emission);
    else registry.remove<Emission>(entity);
    if (saved.doors) registry.emplace_or_replace<OpenDoors>(entity, std::move(*saved.doors));
    else registry.remove<OpenDoors>(entity);
    if (saved.user_data) registry.emplace_or_replace<UserData>(entity, *saved.user_data);
    else registry.remove<UserData>(entity);
    if (saved.own_speed) registry.emplace_or_replace<OwnSpeed>(entity, *saved.own_speed);
    else registry.remove<OwnSpeed>(entity);
    if (saved.lights) registry.emplace_or_replace<Lights>(entity, *saved.lights);
    else registry.remove<Lights>(entity);
    if (saved.animated) registry.emplace_or_replace<Animated>(entity, std::move(*saved.animated));
    else registry.remove<Animated>(entity);
}

void touch(World& world, Entity entity) {
    if (!world.journal || world.journal->entities.contains(entity)) return;
    world.journal->entities.emplace(entity, keep(world.registry, entity));
}

void changed(World& world) {
    if (world.journal) ++world.journal->changes;
}

void touch_level(World& world) {
    if (!world.journal) return;
    if (!world.journal->level) world.journal->level = world.level;
    ++world.journal->changes;
}

// The eye moves in a straight line and the angles evenly, the yaw the shorter way round. How far
// along it is at each tick is the third probe run's: each half of the way is eased by itself, so
// that with a smooth start and stop it leaps from a quarter to three quarters half way.
View camera_at(const SceneCamera& camera, double ms) {
    if (camera.end_ms < 0) return camera.view;
    const double length = static_cast<double>(camera.end_ms - camera.start_ms);
    const float t = length <= 0 ? 1 : static_cast<float>(std::clamp((ms - static_cast<double>(camera.start_ms)) / length, 0.0, 1.0));
    const float eased = t < 0.5f ? (camera.start_smooth ? t * t : camera.stop_smooth ? 1.5f * t : t)
                                 : (camera.stop_smooth ? t * (2 - t) : camera.start_smooth ? 0.25f + 1.5f * (t - 0.5f) : t);
    const View& from = camera.from;
    const View& to = camera.to;
    View now = to;
    for (int axis = 0; axis < 3; ++axis) now.eye[axis] = from.eye[axis] + (to.eye[axis] - from.eye[axis]) * eased;
    now.yaw = from.yaw + std::remainder(to.yaw - from.yaw, 360.0f) * eased;
    now.pitch = from.pitch + (to.pitch - from.pitch) * eased;
    now.roll = from.roll + (to.roll - from.roll) * eased;
    return now;
}

namespace {
// Keeps a list of entities in spawn order.
void insert_in_order(const Registry& registry, std::vector<Entity>& list, Entity entity) {
    const std::uint64_t spawn = registry.get<Identity>(entity).spawn;
    const auto at = std::ranges::lower_bound(list, spawn, {}, [&](Entity other) { return registry.get<Identity>(other).spawn; });
    list.insert(at, entity);
}

void index(World& world, Entity entity) {
    insert_in_order(world.registry, world.spawned, entity);
    insert_in_order(world.registry, world.names[lower(world.registry.get<Identity>(entity).name)], entity);
}

void unindex(World& world, Entity entity) {
    std::erase(world.spawned, entity);
    const auto named = world.names.find(lower(world.registry.get<Identity>(entity).name));
    std::erase(named->second, entity);
    if (named->second.empty()) world.names.erase(named);
}

constexpr const char* door_names[]{"any door", "passenger door", "rear door", "equipment door", "beside", "to spray", "at the flame", "at a free connector"};

std::string describe(const Action& action) {
    switch (action.type) {
    case Action::Type::move:
        if (action.home) return "return to base";
        if (action.door == DoorKind::beside) return "move beside " + action.object_label + (action.flag ? " flag true" : " flag false");
        if (action.door) return "move to " + action.object_label + " " + door_names[static_cast<int>(*action.door)] + (action.flag ? " flag true" : " flag false");
        return "move to " + text(action.target) + (action.flag ? " flag true" : " flag false");
    case Action::Type::wait: return "wait " + seconds(action.remaining_ms) + " s";
    case Action::Type::execute:
        return "execute " + action.command + " on " + action.object_label + " child " + std::to_string(action.child) + (action.flag ? " flag true" : " flag false");
    case Action::Type::enter: return "enter " + action.object_label;
    case Action::Type::leave: return "leave by " + action.object_label;
    case Action::Type::turn: return "turn to " + (action.to_point ? text(action.target) : action.object_label) + (action.remaining_ms > 0 ? " in " + seconds(action.remaining_ms) + " s" : "");
    case Action::Type::equip: return "equip " + std::string(tool_names[static_cast<int>(action.tool)]) + " from " + action.object_label;
    case Action::Type::unequip: return "unequip";
    case Action::Type::heal: return "treat " + action.object_label;
    case Action::Type::lift: return "lift " + action.object_label;
    case Action::Type::load: return "put in " + action.object_label;
    case Action::Type::arrest: return "arrest " + action.object_label + (action.flag ? " fight true" : " fight false");
    case Action::Type::use: return "use " + std::string(tool_names[static_cast<int>(action.tool)]) + " on " + action.object_label + " for " + seconds(action.remaining_ms) + " s";
    case Action::Type::extinguish: {
        char energy[32];
        std::snprintf(energy, sizeof energy, "%.2f", action.energy);
        return "extinguish " + action.object_label + " with " + energy + " a second";
    }
    case Action::Type::cool: return "cool " + action.object_label;
    case Action::Type::show_hide: return action.flag ? "show" : "hide";
    case Action::Type::put_in_base: return "put in base";
    case Action::Type::pick_up: return "pick up " + action.object_label;
    case Action::Type::drop: return "drop";
    case Action::Type::unload: return "unload person";
    case Action::Type::check_connector: return "check a free connector of " + action.object_label;
    case Action::Type::pull: return "pull " + action.object_label;
    case Action::Type::stop_pull: return "stop pulling";
    case Action::Type::use_path: {
        char speed[32];
        std::snprintf(speed, sizeof speed, "%.2f", action.path_speed);
        return "use path '" + action.object_label + "' speed " + speed;
    }
    case Action::Type::nop: return "nothing";
    case Action::Type::interrupt_anim: return "play '" + action.command + "' for " + seconds(action.remaining_ms) + " s";
    case Action::Type::switch_anim: return "play '" + action.command + "' from here on";
    case Action::Type::shoot: return "shoot at " + action.object_label;
    case Action::Type::aim: return "aim";
    case Action::Type::end_aim: return "end aiming";
    case Action::Type::draw: return action.flag ? "draw a pistol" : "put the pistol away";
    case Action::Type::move_to_point: {
        char speed[32];
        std::snprintf(speed, sizeof speed, "%.2f", action.path_speed);
        return "move to " + action.object_label + " at " + text(action.target) + " speed " + speed + (action.remaining_ms > 0 ? " in " + seconds(action.remaining_ms) + " s" : "");
    }
    case Action::Type::fight: return "fight " + action.object_label;
    case Action::Type::throw_stone: return "throw a stone at " + action.object_label;
    case Action::Type::appear: {
        char speed[32];
        std::snprintf(speed, sizeof speed, "%.2f", action.path_speed);
        return std::string("appear from the ground at ") + speed;
    }
    case Action::Type::press: return "use " + action.object_label + " for " + seconds(action.remaining_ms) + " s";
    case Action::Type::enter_house: return "enter " + action.object_label + " to " + text(action.target);
    case Action::Type::leave_house: return "leave " + action.object_label + " to " + text(action.target);
    case Action::Type::scout: return "scout " + action.object_label + " for " + seconds(action.remaining_ms) + " s";
    case Action::Type::throw_tool: return "throw what it holds at " + text(action.target);
    case Action::Type::delete_owner: break;
    }
    return "delete owner";
}

constexpr const char* type_names[]{"move", "wait", "execute", "delete owner", "enter", "leave", "turn", "equip", "unequip", "heal", "lift", "load", "arrest", "use", "extinguish", "cool",
                                   "show or hide", "put in base", "pick up", "drop", "unload", "check connector", "pull", "stop pull", "use path", "nop", "interrupt anim", "shoot", "aim", "end aim", "draw", "move to point", "switch anim", "fight", "throw stone", "appear", "press", "enter house", "leave house", "scout", "throw tool"};
static_assert(std::size(type_names) == static_cast<std::size_t>(Action::last_type) + 1);

std::string queue(const std::deque<Action>& actions) {
    std::string text = "[";
    for (const Action& action : actions) {
        text += (text.size() > 1 ? " " : "") + std::string(action.started ? "*" : "") + std::to_string(action.id);
    }
    return text + "]";
}

// Records what the mission hears of an action, while the world tells actions (ActionEvent).
void tell(World& world, Entity owner, const Action& action, ActionEvent::What what) {
    if (!world.tell_actions) return;
    const bool named = action.object != Entity{} && alive(world, action.object);
    world.action_events.push_back({owner, what, action, named ? world.registry.get<Identity>(action.object).map_id : 0});
}

std::string removal(World& world, Entity entity, const Action& action) {
    if (action.started) tell(world, entity, action, ActionEvent::What::aborted);
    std::string line = "remove " + label(world, entity) + " action " + std::to_string(action.id) + " " + type_names[static_cast<int>(action.type)];
    if (!action.started) return line + ": never started";
    if (action.type == Action::Type::wait) return line + ": aborted with " + seconds(action.remaining_ms - (world.now_ms - action.started_ms)) + " s left";
    return line + ": aborted at " + text(world.registry.get<Position>(entity).value);
}

// The speed a mover's order takes it at, at its best (World::person_speed states a person's).
float order_speed(const World& world, Entity entity) {
    const Registry& registry = world.registry;
    if (registry.get<Identity>(entity).kind == Kind::vehicle) {
        const Cabin* cabin = registry.try_get<Cabin>(entity);
        return cabin && cabin->top_speed > 0 ? cabin->top_speed : world.vehicle_speed;
    }
    const Traits* traits = registry.try_get<Traits>(entity);
    if (!traits) return world.person_speed;
    if (traits->tool == Tool::shears) return shears_speed;
    const bool free = traits->tool == Tool::none && !registry.any_of<Holding, Pulling>(entity);
    return traits->runs && free ? run_speed : world.person_speed;
}

// How many ticks at its best speed a move covers in its first pace ticks: a vehicle gathers speed
// from rest, as much each tick, until accelerate_ms.
double covered(const World& world, Entity entity, std::int64_t pace) {
    const auto ticks = static_cast<double>(pace);
    if (world.registry.get<Identity>(entity).kind != Kind::vehicle) return ticks;
    const std::int64_t gathering = accelerate_ms / world.step_ms;
    if (pace > gathering) return ticks - static_cast<double>(gathering - 1) / 2;
    return static_cast<double>(pace * (pace + 1)) / static_cast<double>(2 * gathering);
}

using Point = std::array<double, 2>;

// Twice the signed area of the triangle o, a, b: positive when b lies left of the way from o to a.
double cross(Point o, Point a, Point b) {
    const double left = (a[0] - o[0]) * (b[1] - o[1]);
    const double right = (a[1] - o[1]) * (b[0] - o[0]);
    return left - right;
}

// The convex hull of points, counter-clockwise.
std::vector<Point> hull(std::vector<Point> points) {
    std::ranges::sort(points);
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3) return points;
    std::vector<Point> made(2 * points.size());
    std::size_t k = 0;
    for (const Point& point : points) {
        while (k >= 2 && cross(made[k - 2], made[k - 1], point) <= 0) --k;
        made[k++] = point;
    }
    for (std::size_t i = points.size() - 1, lower = k + 1; i-- > 0;) {
        while (k >= lower && cross(made[k - 2], made[k - 1], points[i]) <= 0) --k;
        made[k++] = points[i];
    }
    made.resize(k - 1);
    return made;
}

bool in_hull(const std::vector<Point>& hull, Point point) {
    if (hull.size() < 3) return false;
    for (std::size_t i = 0; i < hull.size(); ++i) {
        if (cross(hull[i], hull[(i + 1) % hull.size()], point) < 0) return false;
    }
    return true;
}

// Whether two segments cross, each passing strictly between the other's ends.
bool crossing(Point a, Point b, Point c, Point d) {
    const double ab_c = cross(a, b, c), ab_d = cross(a, b, d), cd_a = cross(c, d, a), cd_b = cross(c, d, b);
    return ((ab_c > 0 && ab_d < 0) || (ab_c < 0 && ab_d > 0)) && ((cd_a > 0 && cd_b < 0) || (cd_a < 0 && cd_b > 0));
}

// The squared distance from a point to a segment.
double distance2(Point point, Point a, Point b) {
    const double dx = b[0] - a[0], dy = b[1] - a[1];
    const double run = dx * dx;
    const double rise = dy * dy;
    const double length2 = run + rise;
    double t = 0;
    if (length2 > 0) {
        const double along_x = (point[0] - a[0]) * dx;
        const double along_y = (point[1] - a[1]) * dy;
        t = std::clamp((along_x + along_y) / length2, 0.0, 1.0);
    }
    const double moved_x = t * dx, moved_y = t * dy;
    const double ex = point[0] - (a[0] + moved_x), ey = point[1] - (a[1] + moved_y);
    const double ex2 = ex * ex;
    const double ey2 = ey * ey;
    return ex2 + ey2;
}

double distance2_xy(Vec3 a, Vec3 b) {
    const double dx = static_cast<double>(a[0]) - b[0], dy = static_cast<double>(a[1]) - b[1];
    const double dx2 = dx * dx;
    const double dy2 = dy * dy;
    return dx2 + dy2;
}

// The corners of a box of a body, seen from above, with the body at a point and turned to a facing.
std::vector<Point> corners_of(const content::RouterBox& box, Vec3 at, Facing facing) {
    std::vector<Point> seen;
    for (std::size_t c = 0; c < 8; ++c) {
        std::array<double, 2> model{box.centre[0], box.centre[1]};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double along = ((c >> axis) & 1 ? 1.0 : -1.0) * box.half[axis];
            for (std::size_t row = 0; row < 2; ++row) {
                const double product = box.rotation[row * 3 + axis] * along;
                model[row] += product;
            }
        }
        const double x_x = facing[0] * model[0], x_y = facing[1] * model[1], y_x = facing[1] * model[0], y_y = facing[0] * model[1];
        seen.push_back({at[0] + (x_x - x_y), at[1] + (y_x + y_y)});
    }
    return seen;
}

// A body's shape seen from above about its origin, facing x: the hull of its boxes, or eight points
// of its circle, which does not turn.
struct Footprint {
    std::vector<Point> points;
    bool turns = false;
};

Footprint footprint_of(const BodyShape& shape) {
    Footprint print;
    if (shape.boxes.empty()) {
        const double r = shape.radius, half = r * 0.7071067811865476;
        print.points = {{r, 0}, {half, half}, {0, r}, {-half, half}, {-r, 0}, {-half, -half}, {0, -r}, {half, -half}};
        return print;
    }
    for (const content::RouterBox& box : shape.boxes) {
        for (const Point& corner : corners_of(box, {}, {1, 0})) print.points.push_back(corner);
    }
    return {hull(std::move(print.points)), true};
}

Footprint footprint_of(const World& world, Entity entity) { return footprint_of(world.collision->shape_of(world.registry.get<Body>(entity).shape)); }

// The outline of a footprint at a point, turned to a facing if it turns.
std::vector<Point> outline_at(const std::vector<Point>& points, bool turns, Point facing, Point at) {
    std::vector<Point> placed;
    for (const Point& point : points) {
        if (!turns) {
            placed.push_back({at[0] + point[0], at[1] + point[1]});
            continue;
        }
        const double x_x = facing[0] * point[0], x_y = facing[1] * point[1], y_x = facing[1] * point[0], y_y = facing[0] * point[1];
        placed.push_back({at[0] + (x_x - x_y), at[1] + (y_x + y_y)});
    }
    return placed;
}

// A person's or vehicle's outline where it stands.
std::vector<Point> outline_of(const World& world, Entity entity) {
    const Footprint print = footprint_of(world, entity);
    const Vec3 at = world.registry.get<Position>(entity).value;
    const Faces* faces = world.registry.try_get<Faces>(entity);
    return outline_at(print.points, print.turns, faces ? Point{faces->value[0], faces->value[1]} : Point{1, 0}, {at[0], at[1]});
}

// How far apart two convex outlines are at least, measured along the normals of their sides. Of two
// that overlap, less than 0: how far one must move to leave the other.
double apart(const std::vector<Point>& a, const std::vector<Point>& b) {
    double most = -std::numeric_limits<double>::infinity();
    for (const auto& [outline, other] : {std::pair{&a, &b}, std::pair{&b, &a}}) {
        for (std::size_t i = 0; i < outline->size(); ++i) {
            const Point &p = (*outline)[i], &q = (*outline)[(i + 1) % outline->size()];
            const double nx = q[1] - p[1], ny = p[0] - q[0];
            const double nx2 = nx * nx, ny2 = ny * ny;
            const double length = std::sqrt(nx2 + ny2);
            if (length == 0) continue;
            double least = std::numeric_limits<double>::infinity();
            for (const Point& point : *other) {
                const double x = (point[0] - p[0]) * nx, y = (point[1] - p[1]) * ny;
                least = std::min(least, (x + y) / length);
            }
            most = std::max(most, least);
        }
    }
    return most;
}

// The facing of one that goes from a point to another.
Facing way_between(Vec3 from, Vec3 to) { return facing_along({static_cast<double>(to[0]) - from[0], static_cast<double>(to[1]) - from[1], 0}).value_or(Facing{1, 0}); }

// Whether contact leaves one out: an occupant, one carried or led, and one a script has hidden.
bool out_of_contact(const World& world, Entity entity) { return world.registry.any_of<Inside, Held, Hidden>(entity); }

// The other persons and vehicles with bodies that contact counts.
std::vector<Entity> other_movers(const World& world, Entity entity) {
    std::vector<Entity> found;
    for (const Entity other : world.spawned) {
        const Kind kind = world.registry.get<Identity>(other).kind;
        if (other != entity && (kind == Kind::person || kind == Kind::vehicle) && world.registry.all_of<Body>(other) && !out_of_contact(world, other)) found.push_back(other);
    }
    return found;
}

// Whether one does not move now, one that waits behind another among them.
bool still(const World& world, Entity entity) {
    const Waiting* waiting = world.registry.try_get<Waiting>(entity);
    return !moving(world, entity) || (waiting && waiting->behind);
}

// Whether a mover stands: it has no orders and follows no path.
bool stands(const World& world, Entity entity) { return !world.registry.all_of<Actions>(entity) && !world.registry.all_of<PathFollow>(entity); }

// Whether one steps aside for another who has no way round it: the player's persons do while they
// have nothing to do (chosen).
bool steps_aside(const World& world, Entity entity) { return world.registry.get<Identity>(entity).kind == Kind::person && world.registry.all_of<Selectable>(entity) && stands(world, entity); }

// The outline of a mover where the move it has started will leave it, facing as it comes there; none
// if it has none, or leaves the map.
std::optional<std::vector<Point>> outline_to_come(const World& world, Entity entity) {
    const auto* actions = world.registry.try_get<Actions>(entity);
    const Action* move = actions ? &actions->queue.front() : nullptr;
    if (!move || move->type != Action::Type::move || !move->started || move->home) return std::nullopt;
    const Footprint print = footprint_of(world, entity);
    const bool known = move->route && move->route->via.size() > 1;
    const Facing last = way_between(known ? move->route->via[move->route->via.size() - 2] : move->from, move->target);
    return outline_at(print.points, print.turns, {last[0], last[1]}, {move->target[0], move->target[1]});
}

// The outlines a mover may not come to stand in: of the others that stand, and where those on the
// move will. at_once is whether it is put there now, where those on the move still are too.
std::vector<std::vector<Point>> places_taken(const World& world, Entity entity, float z, bool at_once = false) {
    const auto level = [&](Vec3 at) { return std::abs(at[2] - z) <= vehicle_agent.height; };
    std::vector<std::vector<Point>> taken;
    for (const Entity other : other_movers(world, entity)) {
        if ((at_once || still(world, other)) && level(world.registry.get<Position>(other).value)) taken.push_back(outline_of(world, other));
        if (auto outline = outline_to_come(world, other); outline && level(world.registry.get<Actions>(other).queue.front().target)) taken.push_back(std::move(*outline));
    }
    return taken;
}

// The points of a grid out to 8 of its steps, in half steps, nearest first.
std::vector<std::array<int, 2>> grid_points() {
    std::vector<std::tuple<int, int, int>> out;
    for (int i = -16; i <= 16; ++i) {
        for (int j = -16; j <= 16; ++j) out.emplace_back(i * i + j * j, j, i);
    }
    std::ranges::sort(out);
    std::vector<std::array<int, 2>> points;
    for (const auto& [away, j, i] : out) points.push_back({i, j});
    return points;
}

// How far a person that stops stays from the others, and a vehicle that stops beside others, which
// leaves a person a way between them (both chosen).
constexpr double person_spacing = 5, vehicle_spacing = 50;

// Where a move ordered to a point ends: there, or, when a mover stands there or is on its way to
// stop there, at the first free point round it: one step of the mover's grid away each way in x and
// y, then the grid's other points, nearest first. On the original persons went 37.5 units aside,
// first toward -x and +y, and vehicles 150, first toward +x and +y; the points after the first are
// chosen, as is the nearest point at once for a point off the ground, as a door may be.
// The mover is taken to face the way from where it is to the point. at_once is whether it is put
// there now, where those on the move still are.
Vec3 free_target(const World& world, Entity entity, Vec3 target, bool at_once = false) {
    if (!world.collision || !world.registry.all_of<Body>(entity)) return target;
    const Identity& identity = world.registry.get<Identity>(entity);
    const bool vehicle = identity.kind == Kind::vehicle;
    const bool over_ground = world.navigation && identity.mover != content::MoverClass::airplane && identity.mover != content::MoverClass::boat && identity.mover != content::MoverClass::ship;
    const WalkMesh* mesh = !over_ground ? nullptr : vehicle ? world.navigation->vehicles.get() : world.navigation->persons.get();
    // Its way ends on the ground nearest the point (walk).
    const Vec3 wanted = target;
    if (const std::optional<Vec3> on = mesh ? nearest_walkable(world.navigation->heights, *mesh, target, 200, 400) : std::nullopt; on && distance2_xy(*on, target) > 1) target = *on;
    const Vec3 from = world.registry.get<Position>(entity).value;
    const std::vector<std::vector<Point>> others = places_taken(world, entity, target[2], at_once);
    const Footprint own = footprint_of(world, entity);
    const auto standing_at = [&](Vec3 at) {
        const Facing facing = way_between(from, at);
        return outline_at(own.points, own.turns, {facing[0], facing[1]}, {at[0], at[1]});
    };
    const auto taken = [&](Vec3 at, double spacing) {
        const std::vector<Point> outline = standing_at(at);
        return std::ranges::any_of(others, [&](const std::vector<Point>& other) { return apart(outline, other) < spacing; });
    };
    // Ground beside a vehicle the map placed touches it.
    if (!taken(target, vehicle ? world.contact_gap : -1)) return target;
    const double step = vehicle ? 150 : 37.5;
    const auto free = [&](double i, double j) -> std::optional<Vec3> {
        const double dx = i * step, dy = j * step;
        const Vec3 point{static_cast<float>(wanted[0] + dx), static_cast<float>(wanted[1] + dy), target[2]};
        if (taken(point, vehicle ? vehicle_spacing : person_spacing)) return std::nullopt;
        if (!mesh) return point;
        // Not where a vehicle's end would reach into a wall, or leave no one a way past it.
        const auto open = [&](const Point& corner) {
            return nearest_walkable(world.navigation->heights, *world.navigation->persons, {static_cast<float>(corner[0]), static_cast<float>(corner[1]), target[2]}, 1, 400).has_value();
        };
        if (vehicle && !std::ranges::all_of(standing_at(point), open)) return std::nullopt;
        return nearest_walkable(world.navigation->heights, *mesh, point, 1, 400);
    };
    const int side = vehicle ? 1 : -1;
    for (const auto& [i, j] : {std::pair{side, 1}, std::pair{-side, 1}, std::pair{-side, -1}, std::pair{side, -1}}) {
        if (target != wanted) break;
        if (const std::optional<Vec3> point = free(i, j)) return *point;
    }
    for (const auto& [i, j] : grid_points()) {
        if (const std::optional<Vec3> point = free(i / 2.0, j / 2.0)) return *point;
    }
    return target;
}

// A person walks the persons' mesh. A vehicle with a class drives on the streets of the map, boats
// and ships on its waterways, and every other class, trains among them, on land streets, over
// the vehicles' mesh off them (chosen without evidence, probe 18). Boats and ships go straight to
// and from their waterways, as the mesh is the ground under the water; helicopters go straight.
// The terrain scripts set areas to does not change a vehicle's way: on the original one drove
// through an area closed to it, ordered before or after it was closed, and at full speed over
// Land, which halves GetSpeedFactor. What it does to a person's way was not tried.
RouteQuery query_for(World& world, Entity entity, const Action& move) {
    RouteQuery query{move.from, move.target, {}, {}, nullptr, nullptr, content::MoverClass::anything};
    const Identity& identity = world.registry.get<Identity>(entity);
    if (move.straight || !world.navigation || !identity.mover || (identity.kind != Kind::vehicle && identity.kind != Kind::person)) return query;
    if (identity.kind == Kind::vehicle && *identity.mover == content::MoverClass::airplane) return query;
    query.navigation = world.navigation;
    query.terrains = world.terrains;
    query.mover = *identity.mover;
    if (identity.kind == Kind::person) {
        query.walk = world.navigation->persons.get();
        return query;
    }
    if (!world.no_terrains || world.no_terrains->size() != world.terrains->size()) world.no_terrains = std::make_shared<const std::vector<std::int32_t>>(world.terrains->size(), -1);
    query.terrains = world.no_terrains;
    const bool water = *identity.mover == content::MoverClass::boat || *identity.mover == content::MoverClass::ship;
    query.network = water ? &world.navigation->water : &world.navigation->land;
    if (water) return query;
    query.walk = world.navigation->vehicles.get();
    if (const Faces* faces = world.registry.try_get<Faces>(entity)) {
        const double dx = static_cast<double>(move.target[0]) - move.from[0], dy = static_cast<double>(move.target[1]) - move.from[1];
        const double dx2 = dx * dx, dy2 = dy * dy, ahead_x = dx * faces->value[0], ahead_y = dy * faces->value[1];
        const double away = std::sqrt(dx2 + dy2);
        // Behind it: in the quarter round its back (chosen).
        query.behind = away <= back_up && ahead_x + ahead_y < -away * 0.7071067811865476;
    }
    return query;
}

// The same with the others that stand, which the way goes round.
RouteQuery query_among(World& world, Entity entity, const Action& move) {
    RouteQuery query = query_for(world, entity, move);
    if (!query.walk || !world.collision || !world.registry.all_of<Body>(entity)) return query;
    const bool vehicle = world.registry.get<Identity>(entity).kind == Kind::vehicle;
    query.room = vehicle ? vehicle_room : person_room;
    query.squeeze = vehicle ? 0 : person_squeeze;
    Footprint print = footprint_of(world, entity);
    query.shape = std::move(print.points);
    query.turns = print.turns;
    if (const Faces* faces = world.registry.try_get<Faces>(entity)) query.facing = {faces->value[0], faces->value[1]};
    for (const Entity other : other_movers(world, entity)) {
        if (still(world, other)) query.standing.push_back({outline_of(world, other), world.registry.get<Position>(other).value[2], false, vehicle ? steps_aside(world, other) : world.registry.get<Identity>(other).kind == Kind::person});
        if (!vehicle || world.registry.get<Identity>(other).kind != Kind::vehicle) continue;
        if (auto outline = outline_to_come(world, other)) query.standing.push_back({std::move(*outline), world.registry.get<Actions>(other).queue.front().target[2], true});
    }
    return query;
}

RouteRequest ask_route(World& world, Entity entity, const Action& move) {
    RouteRequest request{world.generation, world.topology, {}, std::make_shared<Route>()};
    ++world.routes.asked;
    request.job = world.jobs->submit([route = request.route, router = world.router, query = query_among(world, entity, move)] {
        const auto start = std::chrono::steady_clock::now();
        *route = router(query);
        route->took = std::chrono::steady_clock::now() - start;
    });
    return request;
}

// Where a person steps aside to for a mover: the nearest free point off what is left of the mover's
// route, not on the side the mover stands, that it can get to with no more than brushing past
// others and without a detour; else the one with the shortest way there, if there is any.
std::optional<Vec3> place_aside(World& world, Entity person, Entity mover, const Action& move) {
    const Vec3 at = world.registry.get<Position>(person).value;
    RouteQuery query = query_among(world, person, Action{.type = Action::Type::move, .target = at, .from = at});
    if (!query.walk) return std::nullopt;
    // It goes through nobody to get there.
    for (RouteQuery::Standing& other : query.standing) other.yields = false;
    const std::vector<std::vector<Point>> others = places_taken(world, person, at[2]);
    const Footprint own = footprint_of(world, person), print = footprint_of(world, mover);
    const auto swept = [](const Footprint& of, Vec3 from, Vec3 to) {
        const Facing way = way_between(from, to);
        std::vector<Point> over = outline_at(of.points, of.turns, {way[0], way[1]}, {from[0], from[1]});
        for (const Point& point : outline_at(of.points, of.turns, {way[0], way[1]}, {to[0], to[1]})) over.push_back(point);
        return hull(std::move(over));
    };
    std::vector<std::vector<Point>> kept = others;
    const Vec3 its = world.registry.get<Position>(mover).value;
    Vec3 from = its;
    for (std::size_t next = move.next; next < move.route->via.size(); ++next) {
        kept.push_back(swept(print, from, move.route->via[next]));
        from = move.route->via[next];
    }
    const std::vector<Point> stands = outline_of(world, person);
    const auto passes = [&](const Route& route) {
        Vec3 leg = at;
        for (const Vec3& next : route.via) {
            const std::vector<Point> over = swept(own, leg, next);
            if (std::ranges::any_of(others, [&](const std::vector<Point>& other) { return apart(over, other) < std::min<double>(-person_squeeze, apart(stands, other)) - 0.01; })) return false;
            leg = next;
        }
        return route.failure.empty();
    };
    std::optional<Vec3> best;
    double shortest = 0;
    int routes = 0;
    for (const auto& [i, j] : grid_points()) {
        const double dx = i * 18.75, dy = j * 18.75;
        const double toward_x = dx * (static_cast<double>(its[0]) - at[0]), toward_y = dy * (static_cast<double>(its[1]) - at[1]);
        if (toward_x + toward_y > 0) continue;
        const Vec3 point{static_cast<float>(at[0] + dx), static_cast<float>(at[1] + dy), at[2]};
        const Facing way = way_between(at, point);
        const std::vector<Point> outline = outline_at(own.points, own.turns, {way[0], way[1]}, {point[0], point[1]});
        if (std::ranges::any_of(kept, [&](const std::vector<Point>& other) { return apart(outline, other) < person_spacing; })) continue;
        const std::optional<Vec3> on = nearest_walkable(world.navigation->heights, *query.walk, point, 1, 400);
        if (!on) continue;
        query.to = *on;
        const Route route = find_route(query);
        if (passes(route) && (!best || route.length < shortest)) {
            best = on;
            shortest = route.length;
            const double dx2 = dx * dx, dy2 = dy * dy;
            if (shortest <= 1.5 * std::sqrt(dx2 + dy2)) break;
        }
        // The simulation waits for the searches (chosen).
        if (++routes == 8) break;
    }
    return best;
}

// The terrain factor where a mover stands, or 1 on a map without areas. One standing in an area
// closed to its class goes out of it at full speed, and may move within it.
struct Ground {
    float factor = 1;
    bool closed = false;
};

Ground ground_at(const World& world, content::MoverClass mover, Vec3 point) {
    if (!world.navigation || world.navigation->areas.empty()) return {};
    const float factor = factor_at(*world.navigation, *world.terrains, mover, point);
    return factor == 0 ? Ground{1, true} : Ground{factor, false};
}

// Whether a mover that stood on ground may move to a point: not into an area closed to its class,
// unless it is leaving one. It then waits where it is (chosen without evidence, probe 19). A route
// found while the area was already closed goes round it, and crosses its edge only by as much as
// the mesh's cells and polygons stray from the outline; a mover on such a route is not held there
// (chosen without evidence, probe 25). routed is the terrains the route was found with.
bool may_enter(const World& world, content::MoverClass mover, Ground ground, Vec3 point, const std::vector<std::int32_t>* routed = nullptr) {
    if (ground.closed || !ground_at(world, mover, point).closed) return true;
    return routed && factor_at(*world.navigation, *routed, mover, point) == 0;
}

// Moves at most distance from at toward points[next], then on through the points after it.
// Returns whether it passed the last point, with distance left over; otherwise distance is 0.
bool chase(Vec3& at, std::uint32_t& next, const std::vector<Vec3>& points, double& distance) {
    while (next < points.size()) {
        const Vec3 target = points[next];
        std::array<double, 3> offset{};
        double length = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            offset[i] = static_cast<double>(target[i]) - at[i];
            const double square = offset[i] * offset[i];
            length += square;
        }
        length = std::sqrt(length);
        if (length <= distance) {
            at = target;
            distance -= length;
            ++next;
            continue;
        }
        const double fraction = distance / length;
        for (std::size_t i = 0; i < 3; ++i) {
            const double moved = offset[i] * fraction;
            at[i] = static_cast<float>(at[i] + moved);
        }
        distance = 0;
        return false;
    }
    return true;
}

// The distance a mover covers in a tick at speed, in map units.
double tick_distance(const World& world, double speed) {
    const double per_ms = speed / 1000;
    return per_ms * static_cast<double>(world.step_ms);
}

// Whether a mover goes through the one in its way: that one waits, following who waits for whom
// from it leads back to the mover, and the mover is the first of that ring in spawn order.
bool goes_through(const World& world, Entity entity, Entity blocker) {
    const Registry& registry = world.registry;
    std::vector<Entity> ring{blocker};
    for (Entity at = blocker;;) {
        const Waiting* waiting = registry.try_get<Waiting>(at);
        if (!waiting || !waiting->behind || !alive(world, *waiting->behind)) return false;
        const Entity next = *waiting->behind;
        if (next == entity) {
            const std::uint64_t first = registry.get<Identity>(entity).spawn;
            return std::ranges::none_of(ring, [&](Entity other) { return registry.get<Identity>(other).spawn < first; });
        }
        // A ring the mover is not part of.
        if (std::ranges::find(ring, next) != ring.end()) return false;
        ring.push_back(next);
        at = next;
    }
}

// How far a mover may go of the step from where it stands to at, distance along its way, under
// the contact rule advance states: the mover that holds it, if any, the movers it goes through,
// and those it begins to go through now, with why.
struct Clearance {
    double distance = 0;
    std::optional<Entity> behind;
    std::vector<Entity> through;
    std::vector<std::pair<Entity, std::string>> began;
};

// ahead is how far beyond the step it looks. backing is whether it moves with its back to its way.
// tight is whether its way brushes past others (Route::tight).
Clearance clearance(World& world, Entity entity, Vec3 at, double distance, double ahead, bool backing = false, bool tight = false) {
    Clearance result{distance};
    const Vec3 from = world.registry.get<Position>(entity).value;
    std::array<double, 3> chord{};
    double length = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        chord[i] = static_cast<double>(at[i]) - from[i];
        const double square = chord[i] * chord[i];
        length += square;
    }
    length = std::sqrt(length);
    const double reach = length + ahead;
    std::array<double, 3> way{};
    for (std::size_t i = 0; i < 3; ++i) {
        const double along = chord[i] / length;
        way[i] = along * reach;
    }
    Facing facing{1, 0};
    if (const Faces* faces = world.registry.try_get<Faces>(entity)) facing = facing_along(chord).value_or(faces->value);
    if (backing) facing = {-facing[0], -facing[1]};
    const auto counts = [&](std::uint64_t other) {
        const auto met = static_cast<Entity>(other);
        return alive(world, met) && !out_of_contact(world, met);
    };
    std::vector<Collision::Hit> hits = world.collision->sweep(world.registry.get<Body>(entity).id, facing, way, counts);
    const auto spawn = [&](std::uint64_t other) { return world.registry.get<Identity>(static_cast<Entity>(other)).spawn; };
    std::ranges::sort(hits, [&](const Collision::Hit& a, const Collision::Hit& b) { return a.distance != b.distance ? a.distance < b.distance : spawn(a.entity) < spawn(b.entity); });
    const Waiting* waiting = world.registry.try_get<Waiting>(entity);
    const bool ordered = world.registry.all_of<Actions>(entity) && world.registry.get<Actions>(entity).queue.front().type == Action::Type::move;
    // It keeps going through those it went through before that its shape still overlaps or meets
    // ahead.
    if (waiting) {
        for (const Entity other : waiting->through) {
            if (std::ranges::any_of(hits, [&](const Collision::Hit& hit) { return static_cast<Entity>(hit.entity) == other; })) result.through.push_back(other);
        }
    }
    // Whether the step leads farther into one it overlaps, or its turn to the way does. A vehicle
    // with no other way turns into one that stands and does not step aside.
    const auto deeper = [&](Entity other) {
        const Footprint own = footprint_of(world, entity);
        const Point turned{facing[0], facing[1]};
        const std::vector<Point> met = outline_of(world, other);
        const double before = apart(outline_at(own.points, own.turns, turned, {from[0], from[1]}), met);
        if (apart(outline_at(own.points, own.turns, turned, {at[0], at[1]}), met) < before - 0.01) return true;
        const bool may_turn = tight && world.registry.get<Identity>(entity).kind == Kind::vehicle && still(world, other) && !steps_aside(world, other);
        return own.turns && !may_turn && before < 0 && before < apart(outline_of(world, entity), met) - 1;
    };
    const auto brushes = [&](Entity other) {
        if (!tight || world.registry.get<Identity>(entity).kind != Kind::person) return false;
        const Footprint own = footprint_of(world, entity);
        return apart(outline_at(own.points, own.turns, {facing[0], facing[1]}, {at[0], at[1]}), outline_of(world, other)) > -person_squeeze - 1;
    };
    for (const Collision::Hit& hit : hits) {
        const auto other = static_cast<Entity>(hit.entity);
        if (hit.distance >= reach || result.behind || std::ranges::contains(result.through, other)) continue;
        if (brushes(other)) continue;
        // One it overlaps already is not in its way out of it.
        if (hit.overlapping && !(ordered && deeper(other))) continue;
        std::string why;
        if (ordered) {
            // meet says what it does about it.
        } else if (waiting && waiting->behind == other && world.now_ms - waiting->since_ms >= world.stand_ms) {
            if (goes_through(world, entity, other)) why = "each waits for the other";
            else if (stands(world, other)) why = "it has stood in the way " + seconds(world.now_ms - waiting->since_ms) + " s";
        }
        if (!why.empty()) {
            result.through.push_back(other);
            result.began.emplace_back(other, std::move(why));
            continue;
        }
        result.behind = other;
        result.distance = std::max(0.0, std::min(distance, hit.distance - world.contact_gap));
    }
    return result;
}

// Records whether a mover waits after its step and traces each change; one on a path asks the
// mission.
void wait_or_go(World& world, Entity entity, const Clearance& clear, bool on_path) {
    const Waiting* waiting = world.registry.try_get<Waiting>(entity);
    for (const auto& [other, why] : clear.began) note(world, "pass " + label(world, entity) + " through " + label(world, other) + ": " + why);
    if (!clear.behind && clear.through.empty()) {
        if (!waiting) return;
        world.registry.remove<Waiting>(entity);
        note(world, "go on " + label(world, entity));
        return;
    }
    const bool held_before = waiting && clear.behind && waiting->behind == clear.behind;
    if (clear.behind && !held_before) note(world, "halt " + label(world, entity) + " behind " + label(world, *clear.behind) + " at " + text(world.registry.get<Position>(entity).value));
    const bool asks = on_path && clear.behind && (!held_before || world.now_ms - waiting->asked_ms >= ask_ms);
    if (asks) world.contacts.emplace_back(entity, *clear.behind);
    world.registry.emplace_or_replace<Waiting>(entity, clear.behind, held_before ? waiting->since_ms : world.now_ms, asks ? world.now_ms : held_before ? waiting->asked_ms : 0, clear.through);
}

// Whether contact applies to a mover's step this tick: on a map with a collision world, for a
// mover with a body that moves.
bool in_contact(const World& world, Entity entity, Vec3 from, Vec3 at) { return world.collision && world.registry.all_of<Body>(entity) && at != from; }

// What a mover under orders does about the one that holds it (advance states the rule). Returns
// whether it gives its move up.
bool meet(World& world, Entity entity, Action& action, Clearance& clear) {
    const Entity other = *clear.behind;
    const Waiting* waiting = world.registry.try_get<Waiting>(entity);
    if (!waiting || waiting->behind != other) return false;
    const Waiting* its = world.registry.try_get<Waiting>(other);
    const bool held = its && its->behind;
    if (!held && moving(world, other)) return false;
    const std::int64_t waited = world.now_ms - waiting->since_ms;
    // Asked at once, and again every replan_ms while it finds no place.
    if (waited < give_up_ms && (waited - world.step_ms) % replan_ms < world.step_ms && action.route->tight && steps_aside(world, other)) {
        if (const std::optional<Vec3> aside = place_aside(world, other, entity, action)) {
            note(world, label(world, other) + " steps aside for " + label(world, entity));
            push(world, other, Insert::append, Action{.type = Action::Type::move, .target = *aside});
            return false;
        }
    }
    const auto person = [&](Entity of) { return world.registry.get<Identity>(of).kind == Kind::person; };
    std::string_view why;
    if (waited >= world.stand_ms && goes_through(world, entity, other)) why = "each waits for the other";
    else if (waited >= 2 * replan_ms && action.route->tight && !held && person(entity) && person(other)) why = "there is no way round it";
    if (!why.empty()) {
        clear.behind.reset();
        clear.through.push_back(other);
        clear.began.emplace_back(other, why);
        return false;
    }
    if (!held && !action.home && waited >= give_up_ms) {
        note(world, "give up " + label(world, entity) + " action " + std::to_string(action.id) + ": there is no way round " + label(world, other));
        return true;
    }
    const auto spawn = [&](Entity of) { return world.registry.get<Identity>(of).spawn; };
    const bool gives = held && *its->behind == entity && spawn(entity) < spawn(other);
    // Again every replan_ms while it is held.
    if (waited < replan_ms * (gives ? 2 : 1) || waited % replan_ms >= world.step_ms) return false;
    note(world, "replan " + label(world, entity) + " action " + std::to_string(action.id) + " round " + label(world, other));
    action.from = world.registry.get<Position>(entity).value;
    if (!action.home) action.target = free_target(world, entity, action.target);
    action.route.reset();
    action.next = 0;
    action.requested = ask_route(world, entity, action);
    return false;
}

// A tick along a route's points, at the mover's speed, a person's scaled by the terrain it stands
// in, no nearer to a mover in its way than the contact rule lets it. Returns whether it arrived;
// tried is set when the contact rule was applied.
bool drive(World& world, Entity entity, Action& action, bool& tried) {
    Vec3& position = world.registry.get<Position>(entity).value;
    const Identity& identity = world.registry.get<Identity>(entity);
    const std::shared_ptr<const Route> route = action.route;
    // A called vehicle drives in straight.
    const std::vector<Vec3> via = action.straight ? std::vector<Vec3>{route->to} : route->via;
    const bool vehicle = identity.kind == Kind::vehicle;
    const Ground ground = vehicle ? Ground{} : ground_at(world, *identity.mover, position);
    const double ticks = covered(world, entity, action.pace + 1) - covered(world, entity, action.pace);
    const bool backing = route->backing && action.next == 0;
    const double step = tick_distance(world, static_cast<double>(action.speed) * (backing ? 0.5 : 1.0) * ground.factor) * ticks;
    double distance = step;
    Vec3 at = position;
    std::uint32_t next = action.next;
    // It stops where it has backed up to before it goes on ahead.
    const auto go = [&](double& left) {
        if (!backing) return chase(at, next, via, left);
        return chase(at, next, {via.front()}, left) && via.size() == 1;
    };
    bool arrived = go(distance);
    if (!vehicle && !may_enter(world, *identity.mover, ground, at, route->terrains.get())) return false;
    ++action.pace;
    if (!in_contact(world, entity, position, at) || (action.straight && identity.mover == content::MoverClass::airplane)) {
        position = at;
        action.next = next;
        return arrived;
    }
    tried = true;
    // One straight leg after the other, as it turns at each point.
    double left = step - distance;
    while (true) {
        at = position;
        next = action.next;
        const double leg = straight_route(RouteQuery{.from = position, .to = via[next]}).length;
        const double part = std::min(left, leg);
        double going = part;
        arrived = go(going);
        bool held = false, ends = false;
        if (at != position) {
            // No farther ahead than its way goes straight on.
            Clearance clear = clearance(world, entity, at, part, std::min(world.contact_gap, leg - part), backing, route->tight);
            // One driving in ends its way in behind one that stands, and goes on to its target from there.
            ends = clear.behind && (action.straight ? stands(world, *clear.behind) : meet(world, entity, action, clear));
            held = clear.behind.has_value();
            if (held) {
                at = position;
                next = action.next;
                double allowed = clear.distance;
                arrived = action.route && go(allowed);
                action.pace = 0;
            }
            position = at;
            wait_or_go(world, entity, clear, false);
        }
        action.next = next;
        left -= part;
        if (held || ends || arrived || backing || left <= 0) return arrived || ends;
    }
}

// A tick along a path at speed, in the path's units. A vehicle drives its lane as traffic does,
// at the terrain's factor, and stops short of an area closed to its class; a person walks its lane
// too and ignores terrain. Either goes no nearer to a mover in its way than the contact
// rule lets it; tried is set when the rule was applied. Any other object, as mission 17's ice
// floes, moves along its lane as a person does and goes through movers (chosen without
// evidence, probe 50). A loop goes round and a ping-pong path turns back, which the mission hears of
// as of an end (path_events); returns whether the object reached the open end of a forward or
// backward path.
bool follow(World& world, Entity entity, PathFollow& following, double path_speed, bool& tried) {
    const PathLine& line = world.navigation->paths[following.path];
    const Identity& identity = world.registry.get<Identity>(entity);
    const bool vehicle = identity.kind == Kind::vehicle;
    Vec3& position = world.registry.get<Position>(entity).value;
    const content::MoverClass mover = identity.mover.value_or(content::MoverClass::traffic);
    const Ground ground = vehicle ? ground_at(world, mover, position) : Ground{};
    const double speed = path_speed * world.path_speed_unit;
    struct Walked {
        Vec3 at;
        PathFollow state;
        bool ended = false;
        double distance = 0;  // What is left of the distance it was given.
        bool turned = false;  // Whether it came to the end of a loop or a ping-pong path.
    };
    const auto walk_path = [&](double distance) {
        Walked walked{position, following, false, distance};
        // A path whose points all coincide would turn forever; three passes a tick are enough.
        for (int pass = 0; pass < 3 && !walked.ended; ++pass) {
            if (!chase(walked.at, walked.state.next, line.lane[walked.state.reverse], walked.distance)) break;
            switch (line.mode) {
            case content::PathMode::loop:
                walked.state.next = 0;
                walked.turned = true;
                break;
            case content::PathMode::ping_pong:
                walked.state.reverse = !walked.state.reverse;
                walked.state.next = 0;
                walked.turned = true;
                break;
            default: walked.ended = true; break;
            }
        }
        return walked;
    };
    const double step = tick_distance(world, speed * ground.factor);
    Walked walked = walk_path(step);
    if (vehicle && !may_enter(world, mover, ground, walked.at)) return false;
    std::optional<Clearance> clear;
    if (identity.kind != Kind::object && in_contact(world, entity, position, walked.at)) {
        tried = true;
        clear = clearance(world, entity, walked.at, step - walked.distance, walked.ended ? 0 : world.contact_gap);
        if (clear->behind) walked = walk_path(clear->distance);
    }
    position = walked.at;
    following = walked.state;
    if (walked.turned) world.path_events.emplace_back(entity, following);
    if (clear) wait_or_go(world, entity, *clear, true);
    return walked.ended;
}

// The move at the front of an entity's queue that has asked for a route, if any. Only a started
// move asks, and only the first action can have started.
Action* asking(World& world, Entity entity) {
    auto* actions = world.registry.try_get<Actions>(entity);
    return actions && actions->queue.front().requested ? &actions->queue.front() : nullptr;
}

// Frees an entity's slot and its body. Its version moves on, so every handle to it fails from now
// on.
void destroy(World& world, Entity entity) {
    for (Trigger& trigger : world.triggers) std::erase(trigger.inside, entity);
    if (const Body* body = world.registry.try_get<Body>(entity)) world.collision->remove(body->id);
    world.registry.destroy(entity);
}

// An object that has a facing and moved turns to face the way it went, or away from it backing up.
void turn_along(World& world, Entity entity, Vec3 from, bool backing) {
    auto* faces = world.registry.try_get<Faces>(entity);
    if (!faces) return;
    const Vec3 at = world.registry.get<Position>(entity).value;
    const std::array<double, 3> way{static_cast<double>(at[0]) - from[0], static_cast<double>(at[1]) - from[1], 0};
    if (const std::optional<Facing> along = facing_along(way)) faces->value = backing ? Facing{-(*along)[0], -(*along)[1]} : *along;
}

// Moves an entity's body to where the entity stands, turned to its facing.
void carry(World& world, Entity entity) {
    const Body* body = world.registry.try_get<Body>(entity);
    if (!body) return;
    const Faces* faces = world.registry.try_get<Faces>(entity);
    world.collision->move(body->id, world.registry.get<Position>(entity).value, faces ? faces->value : Facing{1, 0});
}

// The facing of a vehicle for its doors: Faces on a map with a collision world, else unturned.
Facing facing_of_vehicle(const World& world, Entity vehicle) {
    const Faces* faces = world.registry.try_get<Faces>(vehicle);
    return faces ? faces->value : Facing{1, 0};
}

// A point of a vehicle's model, turned with the vehicle and moved to where it stands, at its z.
Vec3 to_map(const World& world, Entity vehicle, double x, double y) {
    const Vec3 at = world.registry.get<Position>(vehicle).value;
    const Facing facing = facing_of_vehicle(world, vehicle);
    const double x_x = facing[0] * x, x_y = facing[1] * y, y_x = facing[1] * x, y_y = facing[0] * y;
    return {static_cast<float>(at[0] + (x_x - x_y)), static_cast<float>(at[1] + (y_x + y_y)), at[2]};
}

// Where a person stands for one door: out of it, or if it does not say which way that is, out from
// the side the door is on, or from the end for a door on the centre line.
Vec3 beside(const World& world, Entity vehicle, const Door& door) {
    double x = door.position[0], y = door.position[1];
    const double out = world.door_clearance;
    if (door.out) {
        const double out_x = (*door.out)[0] * out, out_y = (*door.out)[1] * out;
        x += out_x;
        y += out_y;
    } else if (std::abs(y) >= 1) {
        y += y > 0 ? out : -out;
    } else {
        x += x >= 0 ? out : -out;
    }
    return to_map(world, vehicle, x, y);
}

// The doors door_point chooses from: those of the kind, or without any, all of them.
std::vector<const Door*> doors_of(const World& world, Entity vehicle, DoorKind kind) {
    std::vector<const Door*> all, of_kind;
    const Cabin* cabin = world.registry.try_get<Cabin>(vehicle);
    if (!cabin || !cabin->doors) return all;
    constexpr std::int32_t actions[]{-1, 2, 3, 1, -1};
    for (const Door& door : *cabin->doors) {
        all.push_back(&door);
        if (kind == DoorKind::any || door.action == actions[static_cast<int>(kind)]) of_kind.push_back(&door);
    }
    return of_kind.empty() ? all : of_kind;
}

bool made_by(const Journal& journal, Entity entity) { return std::ranges::find(journal.created, entity) != journal.created.end(); }

}

double overlap(const World& world, Entity a, Entity b) { return std::max(0.0, -apart(outline_of(world, a), outline_of(world, b))); }

std::optional<Entity> crowded(const World& world, std::uint32_t shape, Vec3 at, Facing facing) {
    const Footprint print = footprint_of(world.collision->shape_of(shape));
    const std::vector<Point> outline = outline_at(print.points, print.turns, {facing[0], facing[1]}, {at[0], at[1]});
    for (const Entity other : other_movers(world, entt::null)) {
        if (std::abs(world.registry.get<Position>(other).value[2] - at[2]) <= vehicle_agent.height && apart(outline, outline_of(world, other)) < world.contact_gap) return other;
    }
    return std::nullopt;
}

Route straight_route(const RouteQuery& query) {
    Route route{query.from, query.to, {}, 0};
    // No product is added in the expression that makes it: Clang may fuse a * b + c into one
    // rounding where MSVC rounds twice, and both platforms must agree.
    for (std::size_t i = 0; i < 3; ++i) {
        route.offset[i] = static_cast<double>(query.to[i]) - query.from[i];
        const double square = route.offset[i] * route.offset[i];
        route.length += square;
    }
    route.length = std::sqrt(route.length);
    return route;
}

namespace {
// Finds ways over the ground that keep a mover's outline clear of the outlines of those that stand.
class WayRound {
public:
    // margin is how near it goes to the others at most, or less than 0, how far into them. turns_into
    // is whether it may turn into others it starts beside. searches is how many legs it may still
    // search the ground for, less those it does.
    WayRound(const RouteQuery& query, double margin, bool turns_into, int& searches) : query_(query), margin_(margin), turns_into_(turns_into), searches_(searches) {
        for (const Point& point : query.shape) {
            radius_ = std::max(radius_, std::sqrt(distance2(point, {0, 0}, {0, 0})));
            front_ = std::max(front_, std::abs(point[0]));
            side_ = std::max(side_, std::abs(point[1]));
        }
        for (const RouteQuery::Standing& other : query.standing) {
            Circle round;
            for (const Point& corner : other.outline) {
                for (std::size_t i = 0; i < 2; ++i) round.middle[i] += corner[i] / static_cast<double>(other.outline.size());
            }
            for (const Point& corner : other.outline) round.radius = std::max(round.radius, std::sqrt(distance2(corner, round.middle, round.middle)));
            circles_.push_back(round);
        }
    }

    // Whether the mover can go straight from a to b. One that starts at a turned to its way may be
    // near others there, whom it then goes no nearer to; backing, it goes with its back to its way.
    bool clear(Vec3 a, Vec3 b, bool starts, bool backing = false) const {
        for (std::size_t i = 0; i < query_.standing.size(); ++i) {
            if (blocks(i, a, b, starts, backing)) return false;
        }
        return true;
    }

    struct Bend {
        std::vector<Vec3> via;
        bool backing = false;  // Back to the first of them.
    };
    // The shortest way from one point to another over points beside the corners of the outlines in
    // the way, room from them or, where that is too much, as near as it can go. None if it finds none.
    std::optional<Bend> find(Vec3 from, Vec3 to, bool starts) {
        points_ = {from, to};
        legs_.clear();
        starts_ = starts;
        // One beside another pulls out ahead or backs out before it turns.
        backs_ = points_.size();
        if (starts && query_.turns) {
            const auto pull_out = [&](double ahead) {
                const double x = query_.facing[0] * ahead, y = query_.facing[1] * ahead;
                add({from[0] + x, from[1] + y}, from[2], 1);
            };
            for (int lengths = 1; lengths <= 2; ++lengths) pull_out(lengths * front_);
            backs_ = points_.size();
            for (int lengths = 1; lengths <= 3; ++lengths) pull_out(-lengths * front_);
        }
        fronts_ = points_.size();
        std::vector<std::size_t> met;
        bool near = false;
        while (true) {
            std::optional<Bend> way = shortest(met);
            if (!way) {
                if (near) return std::nullopt;
                near = true;
                for (const std::size_t other : met) add_more(other);
                continue;
            }
            const std::optional<std::size_t> other = first_met(from, *way);
            if (!other) return way;
            // One met already, or too many of them.
            if (std::ranges::contains(met, *other) || met.size() == 24) return std::nullopt;
            met.push_back(*other);
            add_corners(*other, std::max(query_.room, side_ + 5));
            if (near) add_more(*other);
        }
    }

private:
    struct Circle {
        Point middle{};
        double radius = 0;
    };
    // A way between two of the points, and whether it is one: how many of those met it is known to
    // keep clear of.
    struct Leg {
        WalkRoute way;
        std::size_t checked = 0;
        bool open = false;
    };

    bool blocks(std::size_t i, Vec3 a, Vec3 b, bool starts, bool backing) const {
        const RouteQuery::Standing& other = query_.standing[i];
        if (other.z < std::min(a[2], b[2]) - vehicle_agent.height || other.z > std::max(a[2], b[2]) + vehicle_agent.height) return false;
        const double dx = static_cast<double>(b[0]) - a[0], dy = static_cast<double>(b[1]) - a[1];
        const double dx2 = dx * dx, dy2 = dy * dy;
        const double length = std::sqrt(dx2 + dy2);
        if (length == 0) return false;
        const Point way{dx / length, dy / length}, start{a[0], a[1]};
        const auto along = [&](Point point, double distance) {
            const double x = way[0] * distance, y = way[1] * distance;
            return Point{point[0] + x, point[1] + y};
        };
        const double near = circles_[i].radius + radius_ + margin_;
        if (distance2(circles_[i].middle, start, along(start, length)) >= near * near) return false;
        std::vector<Point> swept = outline_at(query_.shape, query_.turns, backing ? Point{-way[0], -way[1]} : way, start);
        double least = margin_;
        if (starts) {
            if (const double turned = apart(swept, other.outline); turned < margin_) {
                if (!turns_into_ && query_.turns && turned < 0 && turned < apart(outline_at(query_.shape, true, query_.facing, start), other.outline) - 1) return true;
                least = turned - 0.001;
            }
        }
        for (std::size_t p = 0, points = swept.size(); p < points; ++p) swept.push_back(along(swept[p], length));
        return apart(hull(std::move(swept)), other.outline) < least;
    }

    // The first standing mover in the way of a way.
    std::optional<std::size_t> first_met(Vec3 at, const Bend& way) const {
        for (std::size_t p = 0; p < way.via.size(); ++p) {
            for (std::size_t i = 0; i < query_.standing.size(); ++i) {
                if (blocks(i, at, way.via[p], starts_ && p == 0, way.backing && p == 0)) return i;
            }
            at = way.via[p];
        }
        return std::nullopt;
    }

    // A point on the ground at one or within a distance of it, if there is any.
    void add(Point point, float z, double within) {
        const Vec3 at{static_cast<float>(point[0]), static_cast<float>(point[1]), z};
        const std::optional<Vec3> on = nearest_walkable(query_.navigation->heights, *query_.walk, at, static_cast<float>(within), 400);
        if (on && !std::ranges::contains(points_, *on)) points_.push_back(*on);
    }

    // Points round an outline, away from its sides: at its corners and between them, moved onto the
    // ground where something else stands close by.
    void add_corners(std::size_t i, double away) {
        const std::vector<Point>& outline = query_.standing[i].outline;
        const auto normal = [&](std::size_t side) {
            const Point &p = outline[side % outline.size()], &q = outline[(side + 1) % outline.size()];
            const double length = std::sqrt(distance2(p, q, q));
            return Point{(q[1] - p[1]) / length, (p[0] - q[0]) / length};
        };
        std::vector<Point> corners;
        for (std::size_t c = 0; c < outline.size(); ++c) {
            const Point before = normal(c + outline.size() - 1), after = normal(c);
            const double xx = before[0] * after[0], yy = before[1] * after[1];
            const double out = away / std::max(0.5, 1 + (xx + yy));
            const double x = (before[0] + after[0]) * out, y = (before[1] + after[1]) * out;
            corners.push_back({outline[c][0] + x, outline[c][1] + y});
        }
        for (std::size_t c = 0; c < corners.size(); ++c) {
            const Point &p = corners[c], &q = corners[(c + 1) % corners.size()];
            const int parts = 1 + static_cast<int>(std::sqrt(distance2(p, q, q)) / 100);
            for (int part = 0; part < parts; ++part) {
                const double x = (q[0] - p[0]) * part / parts, y = (q[1] - p[1]) * part / parts;
                add({p[0] + x, p[1] + y}, query_.standing[i].z, away);
            }
        }
    }

    // Points nearer an outline, and as far out as the mover needs to turn there; for one that does
    // not turn, farther out, to get round what stands beside it.
    void add_more(std::size_t i) {
        if (!query_.turns) return add_corners(i, 2 * query_.room);
        add_corners(i, side_ + margin_ + 2);
        add_corners(i, front_ + margin_ + 2);
    }

    // The way over the ground between two of the points, or null if there is none or it leads too
    // near one of those met, which only grow in number.
    const WalkRoute* leg(std::size_t a, std::size_t b, const std::vector<std::size_t>& met) {
        auto [found, added] = legs_.try_emplace({a, b});
        Leg& leg = found->second;
        if (added) leg.way.via = {points_[b]};
        const bool starts = starts_ && a == 0, backing = backs(a, b), end = a == 0 || b == 1;
        const auto kept_clear = [&] {
            for (; leg.checked < met.size(); ++leg.checked) {
                Vec3 at = points_[a];
                for (std::size_t i = 0; i < leg.way.via.size(); ++i) {
                    if (blocks(met[leg.checked], at, leg.way.via[i], starts && i == 0, backing)) return false;
                    at = leg.way.via[i];
                }
            }
            return true;
        };
        if (added) {
            // Only the ends of the way may lie round a corner from the points between, and only so
            // many are searched for, as the simulation waits for the way (chosen).
            const auto straight = [&] { return walks_straight(*query_.navigation, *query_.walk, *query_.terrains, query_.mover, points_[a], points_[b]); };
            if (!end) {
                leg.open = kept_clear() && straight();
            } else if (straight()) {
                leg.open = true;
            } else if (searches_ > 0) {
                --searches_;
                leg.way = walk(*query_.navigation, *query_.walk, *query_.terrains, query_.mover, points_[a], points_[b]);
                leg.open = leg.way.failure.empty() && !(backing && leg.way.via.size() > 1);
            }
            if (leg.open && leg.way.length == 0) leg.way.length = std::sqrt(distance2_xy(points_[a], points_[b]));
        }
        leg.open = leg.open && kept_clear();
        return leg.open ? &leg.way : nullptr;
    }

    // Whether a leg goes back from the start.
    bool backs(std::size_t a, std::size_t b) const { return a == 0 && b >= backs_ && b < fronts_; }

    std::optional<Bend> shortest(const std::vector<std::size_t>& met) {
        const auto straight = [&](std::size_t a, std::size_t b) { return std::sqrt(distance2_xy(points_[a], points_[b])); };
        constexpr double none = std::numeric_limits<double>::infinity();
        std::vector<double> cost(points_.size(), none);
        std::vector<std::size_t> before(points_.size());
        std::vector<bool> done(points_.size());
        cost[0] = 0;
        while (true) {
            std::optional<std::size_t> at;
            for (std::size_t i = 0; i < points_.size(); ++i) {
                if (!done[i] && cost[i] < none && (!at || cost[i] + straight(i, 1) < cost[*at] + straight(*at, 1))) at = i;
            }
            if (!at) return std::nullopt;
            if (*at == 1) break;
            done[*at] = true;
            for (std::size_t to = 1; to < points_.size(); ++to) {
                if (done[to] || cost[*at] + straight(*at, to) >= cost[to]) continue;
                const WalkRoute* way = leg(*at, to, met);
                if (!way) continue;
                // It backs out only where that is much shorter (chosen).
                const double all = cost[*at] + way->length + (backs(*at, to) ? 300 : 0);
                if (all >= cost[to]) continue;
                cost[to] = all;
                before[to] = *at;
            }
        }
        std::vector<std::size_t> passed;
        for (std::size_t at = 1; at != 0; at = before[at]) passed.push_back(at);
        Bend way{{}, backs(0, passed.back())};
        std::size_t last = 0;
        for (const std::size_t at : passed | std::views::reverse) {
            const std::vector<Vec3>& via = legs_.at({last, at}).way.via;
            way.via.insert(way.via.end(), via.begin(), via.end());
            last = at;
        }
        return way;
    }

    const RouteQuery& query_;
    double margin_;
    bool turns_into_;
    int& searches_;
    double radius_ = 0, front_ = 0, side_ = 0;
    std::vector<Circle> circles_;
    // Where the search starts, where it ends, those ahead of the start, those back from it, which
    // reach from backs_ to fronts_, and those round the outlines.
    std::vector<Vec3> points_;
    std::size_t backs_ = 0, fronts_ = 0;
    std::map<std::pair<std::size_t, std::size_t>, Leg> legs_;
    bool starts_ = false;
};

// Bends a route round the standing movers it would touch. Where it finds no way round, the route
// goes on into them, where contact holds the mover, and it returns false.
bool go_round(const RouteQuery& query, Route& route, double margin, bool turns_into, int& searches) {
    bool found = true;
    WayRound round(query, margin, turns_into, searches);
    std::vector<Vec3> way;
    std::size_t next = 0;
    while (next < route.via.size()) {
        if (round.clear(way.empty() ? query.from : way.back(), route.via[next], way.empty())) {
            way.push_back(route.via[next++]);
            continue;
        }
        // To the first of the route's points from which it goes on clear, or else its last; from the
        // last before the others, or from a little before that where there is no room to turn out.
        std::size_t goal = next;
        while (goal + 1 < route.via.size() && !round.clear(route.via[goal], route.via[goal + 1], false)) ++goal;
        std::optional<WayRound::Bend> bend;
        std::size_t kept = way.size();
        for (int tries = 0; !bend && tries < 8; ++tries) {
            if (tries > 0 && kept > 0 && kept + 3 > way.size()) {
                --kept;
            } else if (tries > 0) {
                if (goal + 1 == route.via.size()) break;
                goal = route.via.size() - 1;
                kept = way.size();
            }
            bend = round.find(kept == 0 ? query.from : way[kept - 1], route.via[goal], kept == 0);
        }
        if (!bend) {
            way.insert(way.end(), route.via.begin() + static_cast<std::ptrdiff_t>(next), route.via.end());
            found = false;
            break;
        }
        way.resize(kept);
        if (kept == 0) route.backing = bend->backing;
        way.insert(way.end(), bend->via.begin(), bend->via.end());
        next = goal + 1;
    }
    route.via = std::move(way);
    route.length = 0;
    Vec3 at = query.from;
    for (const Vec3& point : route.via) {
        route.length += straight_route(RouteQuery{.from = at, .to = point}).length;
        at = point;
    }
    return found;
}

// The way without regard to the movers on it.
Route way_there(const RouteQuery& query) {
    Route route{query.from, query.to, {}, 0, {}, {}, {}, false};
    route.terrains = query.terrains;
    // Legs searched while choosing the street to join or leave, kept so that the leg the route then
    // takes is not searched again.
    std::vector<std::tuple<Vec3, Vec3, WalkRoute>> searched;
    const auto walked = [&](Vec3 from, Vec3 to) {
        for (const auto& [a, b, leg] : searched) {
            if (a == from && b == to) return leg;
        }
        return walk(*query.navigation, *query.walk, *query.terrains, query.mover, from, to);
    };
    if (query.network && !query.network->lanes.empty()) {
        // A leg the mesh does not reach at an end stays straight, so it passes (probe 26).
        const GroundTest ground = [&](Vec3 a, Vec3 b) {
            WalkRoute leg = walked(a, b);
            const bool passes = leg.failure.empty() || leg.start_off || leg.end_off;
            searched.emplace_back(a, b, std::move(leg));
            return passes;
        };
        StreetRoute found = route_streets(*query.navigation, *query.network, *query.terrains, query.mover, query.from, query.to, query.walk ? &ground : nullptr);
        route.by_street = true;
        route.failure = std::move(found.failure);
        if (!route.failure.empty() || !query.walk) {
            route.via = std::move(found.via);
            route.length = found.length;
            return route;
        }
        // The street to join and leave is the nearest whose leg the vehicles' mesh passes, of
        // those a straight line reaches (route_streets); the legs to it and from it go over the
        // mesh. A leg with an end the mesh does not reach, such as a street on an overpass, stays
        // a straight line, as before (both chosen without evidence, probe 26). found.via ends at
        // the target; the point before it is where the vehicle leaves the street.
        const std::vector<Vec3>& lanes = found.via;
        route.onto = found.onto;
        std::vector<Vec3> via;
        const auto append = [&](const std::vector<Vec3>& points) {
            for (const Vec3& point : points) {
                if (point != (via.empty() ? query.from : via.back())) via.push_back(point);
            }
        };
        if (lanes.size() == 1) {
            WalkRoute only = walked(query.from, query.to);
            if (!only.failure.empty()) route.failure = "over the ground: " + only.failure;
            append(only.via);
        } else {
            if (query.from != lanes.front()) {
                WalkRoute onto = walked(query.from, lanes.front());
                if (onto.start_off || onto.end_off) {
                    onto = {{lanes.front()}, 0, {}, false, false};
                } else if (!onto.failure.empty()) {
                    route.failure = "onto the street: " + onto.failure;
                    return route;
                }
                append(onto.via);
            }
            append(std::vector<Vec3>(lanes.begin(), lanes.end() - 1));
            if (lanes[lanes.size() - 2] != query.to) {
                WalkRoute off = walked(lanes[lanes.size() - 2], query.to);
                if (off.start_off || off.end_off) {
                    off = {{query.to}, 0, {}, false, false};
                } else if (!off.failure.empty()) {
                    route.failure = "off the street: " + off.failure;
                    return route;
                }
                append(off.via);
            }
        }
        if (!route.failure.empty()) return route;
        Vec3 last = query.from;
        for (const Vec3& point : via) {
            const Route leg = straight_route(RouteQuery{last, point, {}, {}, nullptr, nullptr, content::MoverClass::anything});
            route.length += leg.length;
            last = point;
        }
        if (via.empty()) via.push_back(query.to);
        route.via = std::move(via);
        return route;
    }
    if (query.walk) {
        WalkRoute found = walked(query.from, query.to);
        route.via = std::move(found.via);
        route.length = found.length;
        route.failure = std::move(found.failure);
        return route;
    }
    return straight_route(query);
}
}

Route find_route(const RouteQuery& query) {
    // How near a way goes to the others at most: a vehicle farther than a person (chosen).
    const double margin = query.squeeze > 0 ? 4 : 10;
    int searches = 100;
    if (query.behind && query.walk) {
        const WalkRoute back = walk(*query.navigation, *query.walk, *query.terrains, query.mover, query.from, query.to);
        if (back.failure.empty() && back.via.size() == 1 && WayRound(query, margin, false, searches).clear(query.from, back.via.front(), true, true)) return Route{query.from, query.to, {}, back.length, back.via, {}, {}, false, true, query.terrains};
    }
    Route route = way_there(query);
    if (route.by_street && query.walk) {
        RouteQuery over_ground = query;
        over_ground.network = nullptr;
        Route ground = way_there(over_ground);
        const bool off_road = straight_route(query).length <= street_reach || route.onto > street_reach;
        if (ground.failure.empty() && (off_road || !route.failure.empty() || ground.length * street_detour < route.length)) route = std::move(ground);
    }
    if (query.standing.empty() || !route.failure.empty()) return route;
    const bool vehicle = query.squeeze == 0;
    Route round;
    std::optional<Route> long_way;
    const auto clear_of = [&](const RouteQuery& those, bool tight) {
        round = route;
        round.tight = tight;
        if (!go_round(those, round, tight && !vehicle ? -query.squeeze : margin, tight && vehicle, searches)) return false;
        // A person rather squeezes through than goes round the block (chosen).
        if (vehicle || round.length <= 2 * route.length + 200) return true;
        if (!long_way) long_way = round;
        return false;
    };
    if (clear_of(query, false)) return round;
    // The places others are on their way to only count while there is a way round them, and then
    // those who step aside do.
    RouteQuery now = query;
    if (std::erase_if(now.standing, [](const RouteQuery::Standing& other) { return other.comes; }) > 0 && clear_of(now, false)) return round;
    if (clear_of(now, true)) return round;
    if (std::erase_if(now.standing, [](const RouteQuery::Standing& other) { return other.yields; }) > 0 && clear_of(now, true)) return round;
    return long_way.value_or(round);
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

void clear(World& world) {
    if (world.journal) throw std::logic_error("a world was cleared while a callback's changes were being recorded");
    for (const Entity entity : world.spawned) {
        if (const Action* move = asking(world, entity)) {
            world.jobs->cancel(move->requested->job);
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(move->id) + ": the world is unloading");
        }
    }
    // Destroying an entity bumps its slot's version, which the registry keeps. The collision world
    // goes whole with its bodies.
    world.registry.clear();
    world.collision.reset();
    world.ticks = {};
    for (auto&& [id, storage] : world.registry.storage()) storage.shrink_to_fit();
    std::vector<Entity>().swap(world.spawned);
    world.names.clear();
    std::vector<Entity>().swap(world.selection);
    std::vector<Trigger>().swap(world.triggers);
    std::vector<std::pair<Entity, Entity>>().swap(world.contacts);
    world.next_spawn = 0;
    world.next_id = 1;
    world.now_ms = 0;
    world.money = 0;
    world.objects_selectable = true;
    std::vector<content::E4mEntryExit>().swap(world.gates);
    world.start_view = {};
    std::vector<content::E4mCamera>().swap(world.camera_locations);
    world.placed_facings.clear();
    std::vector<Entity>().swap(world.leaving);
    world.harmed.clear();
    std::vector<Timer>().swap(world.timers);
    world.next_action = 1;
    world.next_timer = 1;
    world.topology = 0;
    world.navigation.reset();
    world.terrains.reset();
    world.routes = {};
    std::vector<content::Material>().swap(world.materials);
    world.material_names.clear();
    std::vector<std::pair<std::string, FireObject>>().swap(world.loose_fires);
    world.fire_idle = true;
    world.next_hose = 1;
    world.fires = {};
    world.level = {};
    world.tell_actions = false;
    std::vector<ActionEvent>().swap(world.action_events);
    std::vector<std::pair<Entity, PathFollow>>().swap(world.path_events);
    ++world.generation;
}

Entity spawn(World& world, Identity identity, Vec3 position, std::vector<std::string> commands) {
    const Entity entity = world.registry.create();
    identity.spawn = world.next_spawn++;
    world.registry.emplace<Identity>(entity, std::move(identity));
    world.registry.emplace<Position>(entity, position);
    if (!commands.empty()) world.registry.emplace<Commands>(entity, std::move(commands));
    index(world, entity);
    ++world.topology;
    if (world.journal) {
        world.journal->created.push_back(entity);
        changed(world);
    }
    return entity;
}

void embody(World& world, Entity entity, std::uint32_t shape, const std::array<float, 9>& rotation) {
    const Kind kind = world.registry.get<Identity>(entity).kind;
    const bool mover = kind == Kind::person || kind == Kind::vehicle;
    const Facing facing = kind == Kind::vehicle ? facing_of(rotation) : Facing{1, 0};
    if (kind == Kind::vehicle) world.registry.emplace<Faces>(entity, facing);
    const std::uint32_t id = world.collision->add(static_cast<std::uint64_t>(entity), shape, mover, world.registry.get<Position>(entity).value, rotation, facing);
    world.registry.emplace<Body>(entity, id, shape);
}

void remove_object(World& world, Entity entity) {
    changed(world);
    note(world, "delete " + label(world, entity));
    if (std::ranges::contains(world.selection, entity)) deselect(world, entity, "deleted");
    if (const Inside* inside = world.registry.try_get<Inside>(entity)) {
        const Entity vehicle = inside->vehicle;
        touch(world, vehicle);
        Cabin& cabin = world.registry.get<Cabin>(vehicle);
        std::erase(inside->squad ? cabin.squad : inside->transport ? cabin.transports : cabin.passengers, entity);
        note(world, "unseat " + label(world, entity) + " from " + label(world, vehicle) + ": deleted");
    }
    if (const Coupled* coupled = world.registry.try_get<Coupled>(entity)) uncouple(world, coupled->train, entity, "deleted");
    if (const Holding* holding = world.registry.try_get<Holding>(entity)) {
        // The person it led stays arrested, as on the original.
        release(world, entity, "its holder was deleted");
    }
    if (const Held* held = world.registry.try_get<Held>(entity)) release(world, held->by, "it was deleted");
    if (world.registry.all_of<Pulling>(entity)) let_go(world, entity, "it was deleted");
    if (const Pulled* pulled = world.registry.try_get<Pulled>(entity)) let_go(world, pulled->by, label(world, entity) + " was deleted");
    if (world.registry.all_of<Hose>(entity)) disconnect_hose(world, entity, "it was deleted");
    else if (world.registry.all_of<Cabin>(entity)) disconnect_hose(world, entity, label(world, entity) + " was deleted");
    if (const Cabin* cabin = world.registry.try_get<Cabin>(entity)) {
        // A copy, as each delete takes its occupant off the lists.
        std::vector<Entity> occupants = cabin->passengers;
        occupants.insert(occupants.end(), cabin->transports.begin(), cabin->transports.end());
        occupants.insert(occupants.end(), cabin->squad.begin(), cabin->squad.end());
        for (const Entity occupant : occupants) remove_object(world, occupant);
    }
    // A train's waggons stay where they stand, as in the third probe run.
    while (const Train* train = world.registry.try_get<Train>(entity)) uncouple(world, entity, train->waggons.back().entity, "the train was deleted");
    if (const auto* actions = world.registry.try_get<Actions>(entity)) {
        for (const Action& action : actions->queue) {
            note(world, removal(world, entity, action));
            if (!action.requested) continue;
            // An undo that brings the entity back changes the topology again, so this request is
            // asked for again at the boundary, not waited for.
            world.jobs->cancel(action.requested->job);
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(action.id) + ": the object was deleted");
        }
    }
    unindex(world, entity);
    ++world.topology;
    if (world.journal) {
        world.registry.emplace<Removed>(entity);
        world.journal->deleted.push_back(entity);
    } else {
        destroy(world, entity);
    }
}

bool alive(const World& world, Entity entity) { return world.registry.valid(entity) && !world.registry.all_of<Removed>(entity); }

std::string label(const World& world, Entity entity) {
    const Identity& identity = world.registry.get<Identity>(entity);
    if (identity.kind == Kind::floor) return "floor";
    return "#" + std::to_string(identity.map_id) + " '" + identity.name + "'";
}

std::string text(Vec3 position) {
    char text[96];
    std::snprintf(text, sizeof text, "(%.2f, %.2f, %.2f)", position[0], position[1], position[2]);
    return text;
}

void note(World& world, std::string_view line) { world.trace.push_back(seconds(world.now_ms) + " " + std::string(line)); }

void push(World& world, Entity entity, Insert mode, Action action) {
    touch(world, entity);
    changed(world);
    std::deque<Action>& actions = world.registry.get_or_emplace<Actions>(entity).queue;
    action.id = world.next_action++;
    action.started = false;
    std::vector<std::string> effects;
    const auto remove_first = [&] {
        effects.push_back(removal(world, entity, actions.front()));
        actions.pop_front();
    };
    switch (mode) {
    case Insert::newlist: {
        // A started execute action is running its command, and stays: on the original an
        // ACTION_NEWLIST pushed from that command's PushActions left it in the list.
        const std::size_t kept = !actions.empty() && actions.front().started && actions.front().type == Action::Type::execute ? 1 : 0;
        while (actions.size() > kept) {
            effects.push_back(removal(world, entity, actions[kept]));
            actions.erase(actions.begin() + static_cast<std::ptrdiff_t>(kept));
        }
        actions.push_back(action);
        break;
    }
    case Insert::append: actions.push_back(action); break;
    case Insert::insert:
        if (!actions.empty() && actions.front().started) {
            // Suspended, not aborted: it starts again when it is first again (probe 14).
            Action& running = actions.front();
            if (running.type == Action::Type::wait) running.remaining_ms -= world.now_ms - running.started_ms;
            running.started = false;
            // It asks again from where it stands when it starts again.
            running.requested.reset();
            running.route.reset();
            effects.push_back("suspend " + label(world, entity) + " action " + std::to_string(running.id) + " at " + text(world.registry.get<Position>(entity).value));
        }
        actions.push_front(action);
        break;
    case Insert::insert_after_first: actions.insert(actions.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(1, actions.size())), action); break;
    case Insert::replace_first:
        if (!actions.empty() && actions.front().started) {
            // The original ends a running action inside the push as finished (OnPostAction, not
            // OnAbortAction), and the new one is current at once with no OnPreAction: seen for a
            // move replaced by a wait. The replaced action does not take the effect finishing
            // has for an arrest, a use or a return to base, which was not observed.
            const Action& running = actions.front();
            tell(world, entity, running, ActionEvent::What::finished);
            const std::string line = "finish " + label(world, entity) + " action " + std::to_string(running.id);
            effects.push_back((running.type == Action::Type::move ? line + " move at " + text(world.registry.get<Position>(entity).value)
                                                                 : line + " " + type_names[static_cast<int>(running.type)]) +
                              ": replaced");
            actions.pop_front();
            action.quiet = true;
        } else if (!actions.empty()) {
            remove_first();
        }
        actions.push_front(action);
        break;
    }
    constexpr const char* modes[]{"newlist", "append", "insert", "insertafterfirst", "replacefirst"};
    note(world, "push " + label(world, entity) + " action " + std::to_string(action.id) + " " + describe(action) + " " + modes[static_cast<int>(mode)] + " queue " + queue(actions));
    for (const std::string& effect : effects) note(world, effect);
}

Vec3 connector_point(const World& world, Entity vehicle, std::size_t index) { return beside(world, vehicle, (*world.registry.get<Cabin>(vehicle).connectors)[index]); }

namespace {
// Where the axes through a vehicle's origin leave its box, the one nearest a point, for one whose
// body is made of boxes. The two at its sides are as the third probe run gave them.
std::optional<Vec3> nearest_side(const World& world, Entity vehicle, Vec3 near) {
    const Body* body = world.collision ? world.registry.try_get<Body>(vehicle) : nullptr;
    if (!body || world.collision->shape_of(body->shape).boxes.empty()) return std::nullopt;
    std::vector<Point> corners;
    for (const content::RouterBox& box : world.collision->shape_of(body->shape).boxes) {
        for (const Point& corner : corners_of(box, {}, {1, 0})) corners.push_back(corner);
    }
    const auto [x0, x1] = std::ranges::minmax(corners | std::views::transform([](const Point& point) { return point[0]; }));
    const auto [y0, y1] = std::ranges::minmax(corners | std::views::transform([](const Point& point) { return point[1]; }));
    std::optional<Vec3> best;
    for (const Point& side : {Point{0, y0}, Point{0, y1}, Point{x0, 0}, Point{x1, 0}}) {
        const Vec3 point = to_map(world, vehicle, side[0], side[1]);
        if (!best || distance2_xy(point, near) < distance2_xy(*best, near)) best = point;
    }
    return best;
}
}

Vec3 door_point(const World& world, Entity vehicle, DoorKind kind, std::optional<Vec3> near) {
    if (kind == DoorKind::extinguish || kind == DoorKind::flame) return fire_point(world, vehicle, kind == DoorKind::flame, near.value_or(world.registry.get<Position>(vehicle).value));
    if (kind == DoorKind::connector) {
        const Cabin* cabin = world.registry.try_get<Cabin>(vehicle);
        if (cabin && cabin->connectors && !cabin->connectors->empty()) {
            const Vec3 from = near.value_or(world.registry.get<Position>(vehicle).value);
            const bool any_free = connector_free(world, vehicle);
            std::optional<std::size_t> chosen;
            double best = 0;
            for (std::size_t i = 0; i < cabin->connectors->size(); ++i) {
                if (any_free && i < cabin->hoses.size() && cabin->hoses[i]) continue;
                const double d2 = distance2_xy(connector_point(world, vehicle, i), from);
                if (chosen && d2 >= best) continue;
                chosen = i;
                best = d2;
            }
            return connector_point(world, vehicle, *chosen);
        }
        kind = DoorKind::any;
    }
    if (world.registry.get<Identity>(vehicle).kind != Kind::vehicle) {
        const Vec3 at = world.registry.get<Position>(vehicle).value;
        std::array<double, 3> way{1, 0, 0};
        if (near) {
            const double dx = static_cast<double>((*near)[0]) - at[0], dy = static_cast<double>((*near)[1]) - at[1];
            const double dx2 = dx * dx;
            const double dy2 = dy * dy;
            const double length = std::sqrt(dx2 + dy2);
            if (length > 0) way = {dx / length, dy / length, 0};
        }
        float away = object_clearance;
        if (kind == DoorKind::treat) away = treat_distance;
        if (kind == DoorKind::touch) away = arrest_distance;
        if (kind == DoorKind::load_up) away = lift_distance;
        if (kind == DoorKind::surface) away = pull_distance;
        const double out_x = way[0] * away, out_y = way[1] * away;
        return {static_cast<float>(at[0] + out_x), static_cast<float>(at[1] + out_y), at[2]};
    }
    if (kind == DoorKind::any && near) {
        if (const std::optional<Vec3> side = nearest_side(world, vehicle, *near)) return *side;
    }
    const std::vector<const Door*> doors = doors_of(world, vehicle, kind);
    if (doors.empty()) return to_map(world, vehicle, 0, -(static_cast<double>(vehicle_agent.radius) + world.door_clearance));
    if (!near) return beside(world, vehicle, *doors.front());
    Vec3 best = beside(world, vehicle, *doors.front());
    double best2 = distance2_xy(best, *near);
    for (std::size_t i = 1; i < doors.size(); ++i) {
        const Vec3 point = beside(world, vehicle, *doors[i]);
        const double d2 = distance2_xy(point, *near);
        if (d2 < best2) {
            best = point;
            best2 = d2;
        }
    }
    return best;
}

std::optional<Entity> enclosing(const World& world, Entity person) {
    for (const Entity vehicle : world.spawned) {
        const Enclosing* enclosure = world.registry.try_get<Enclosing>(vehicle);
        if (enclosure && enclosure->person == person && encloses(world, vehicle)) return vehicle;
    }
    return std::nullopt;
}

bool encloses(const World& world, Entity vehicle) {
    const Flags* flags = world.registry.try_get<Flags>(vehicle);
    const Enclosing* enclosing = world.registry.try_get<Enclosing>(vehicle);
    return flags && (flags->bits & enclosed_flag) && enclosing && alive(world, enclosing->person);
}

bool treated(const World& world, Entity person) {
    for (const Entity entity : world.spawned) {
        const auto* actions = world.registry.try_get<Actions>(entity);
        const Action* first = actions ? &actions->queue.front() : nullptr;
        if (first && first->started && first->type == Action::Type::heal && first->object == person) return true;
    }
    return false;
}

bool moving(const World& world, Entity vehicle) {
    if (const auto* actions = world.registry.try_get<Actions>(vehicle)) {
        const Action& first = actions->queue.front();
        return first.started && (first.type == Action::Type::move || first.type == Action::Type::use_path);
    }
    return world.registry.all_of<PathFollow>(vehicle);
}

std::string seat_refusal(const World& world, Entity person, Entity vehicle, bool transport) {
    const Registry& registry = world.registry;
    if (registry.get<Identity>(person).kind != Kind::person) return label(world, person) + " is not a person";
    if (const Inside* inside = registry.try_get<Inside>(person)) return label(world, person) + " is inside " + label(world, inside->vehicle) + " already";
    const Cabin* cabin = registry.try_get<Cabin>(vehicle);
    if (registry.get<Identity>(vehicle).kind != Kind::vehicle || !cabin) return label(world, vehicle) + " is not a vehicle";
    const std::size_t taken = (transport ? cabin->transports : cabin->passengers).size();
    const std::int32_t seats = transport ? cabin->transport_seats : cabin->passenger_seats;
    if (static_cast<std::int64_t>(taken) >= seats) {
        return label(world, vehicle) + " has no free " + (transport ? "transport" : "passenger") + " seat (" + std::to_string(taken) + " of " + std::to_string(seats) + " taken)";
    }
    return {};
}

void seat(World& world, Entity person, Entity vehicle, bool transport, std::string_view how) {
    // Seated by a script, a held person leaves its holder and a holder puts its person down.
    if (const Held* held = world.registry.try_get<Held>(person)) release(world, held->by, "it got into " + label(world, vehicle));
    if (world.registry.all_of<Holding>(person)) release(world, person, "its holder got into " + label(world, vehicle));
    if (world.registry.all_of<Pulling>(person)) let_go(world, person, "it got into " + label(world, vehicle));
    touch(world, person);
    touch(world, vehicle);
    changed(world);
    Cabin& cabin = world.registry.get<Cabin>(vehicle);
    std::vector<Entity>& seated = transport ? cabin.transports : cabin.passengers;
    seated.push_back(person);
    world.registry.emplace<Inside>(person, vehicle, transport);
    world.registry.get<Position>(person).value = world.registry.get<Position>(vehicle).value;
    world.registry.remove<Waiting>(person);
    if (std::ranges::contains(world.selection, person)) deselect(world, person, "it got into " + label(world, vehicle));
    note(world, "enter " + label(world, person) + " into " + label(world, vehicle) + " (" + std::string(how) + "): " + (transport ? "transport " : "passenger ") + std::to_string(seated.size()) +
                    " of " + std::to_string(transport ? cabin.transport_seats : cabin.passenger_seats));
}

void unseat(World& world, Entity person, std::string_view how) {
    touch(world, person);
    const Inside inside = world.registry.get<Inside>(person);
    touch(world, inside.vehicle);
    changed(world);
    Cabin& cabin = world.registry.get<Cabin>(inside.vehicle);
    std::erase(inside.squad ? cabin.squad : inside.transport ? cabin.transports : cabin.passengers, person);
    world.registry.remove<Inside>(person);
    // Em4.exe looks for a free position too. That it is found as a move's end is, and that the
    // person faces away from the vehicle, is chosen without evidence.
    const Vec3 at = free_target(world, person, door_point(world, inside.vehicle, inside.transport || inside.squad ? DoorKind::rear : DoorKind::passenger), true);
    if (world.registry.all_of<Faces>(inside.vehicle)) world.registry.emplace_or_replace<Faces>(person, way_between(world.registry.get<Position>(person).value, at));
    world.registry.get<Position>(person).value = at;
    // Its body comes out with it; it stayed where the person got in.
    if (world.collision) carry(world, person);
    note(world, "leave " + label(world, person) + " from " + label(world, inside.vehicle) + " (" + std::string(how) + ") at " + text(at));
}

void add_squad(World& world, Entity vehicle, Entity person) {
    const Registry& registry = world.registry;
    if (registry.get<Identity>(person).kind != Kind::person) throw std::invalid_argument(label(world, person) + " is not a person");
    if (const Inside* inside = registry.try_get<Inside>(person)) throw std::invalid_argument(label(world, person) + " is inside " + label(world, inside->vehicle) + " already");
    if (registry.get<Identity>(vehicle).kind != Kind::vehicle || !registry.all_of<Cabin>(vehicle)) throw std::invalid_argument(label(world, vehicle) + " is not a vehicle");
    if (const Held* held = registry.try_get<Held>(person)) release(world, held->by, "it got into " + label(world, vehicle));
    if (world.registry.all_of<Holding>(person)) release(world, person, "its holder got into " + label(world, vehicle));
    if (world.registry.all_of<Pulling>(person)) let_go(world, person, "it got into " + label(world, vehicle));
    touch(world, person);
    touch(world, vehicle);
    changed(world);
    std::vector<Entity>& squad = world.registry.get<Cabin>(vehicle).squad;
    squad.push_back(person);
    world.registry.emplace<Inside>(person, vehicle, false, true);
    world.registry.get<Position>(person).value = world.registry.get<Position>(vehicle).value;
    world.registry.remove<Waiting>(person);
    if (std::ranges::contains(world.selection, person)) deselect(world, person, "it got into " + label(world, vehicle));
    note(world, "enter " + label(world, person) + " into " + label(world, vehicle) + " (AddSquad): squad " + std::to_string(squad.size()));
}

void set_seats(World& world, Entity vehicle, bool transport, std::int32_t seats) {
    Cabin& cabin = world.registry.get<Cabin>(vehicle);
    const std::size_t taken = (transport ? cabin.transports : cabin.passengers).size();
    const char* kind = transport ? "transport" : "passenger";
    if (seats < 0 || static_cast<std::size_t>(seats) < taken) {
        throw std::invalid_argument(std::to_string(seats) + " " + kind + " seats for " + label(world, vehicle) + ", where " + std::to_string(taken) + " sit");
    }
    touch(world, vehicle);
    changed(world);
    Cabin& changed_cabin = world.registry.get<Cabin>(vehicle);
    (transport ? changed_cabin.transport_seats : changed_cabin.passenger_seats) = seats;
    changed_cabin.set = true;
    note(world, "seats " + label(world, vehicle) + ": " + std::to_string(changed_cabin.passenger_seats) + " passengers, " + std::to_string(changed_cabin.transport_seats) + " transports");
}

namespace {
void keep_selection(World& world) {
    changed(world);
    if (world.journal && !world.journal->selection) world.journal->selection = world.selection;
}
}

std::string select_refusal(const World& world, Entity entity) {
    if (!world.objects_selectable) return "the mission has made nothing selectable";
    if (!world.registry.all_of<Selectable>(entity)) return label(world, entity) + " is not selectable";
    if (const Inside* inside = world.registry.try_get<Inside>(entity)) return label(world, entity) + " is inside " + label(world, inside->vehicle);
    return {};
}

void select(World& world, Entity entity, std::string_view how) {
    if (std::ranges::contains(world.selection, entity)) return;
    keep_selection(world);
    world.selection.push_back(entity);
    note(world, "select " + label(world, entity) + " (" + std::string(how) + ")");
}

void deselect(World& world, Entity entity, std::string_view why) {
    if (!std::ranges::contains(world.selection, entity)) return;
    keep_selection(world);
    std::erase(world.selection, entity);
    note(world, "deselect " + label(world, entity) + ": " + std::string(why));
}

void set_objects_selectable(World& world, bool selectable) {
    changed(world);
    if (world.journal && !world.journal->objects_selectable) world.journal->objects_selectable = world.objects_selectable;
    world.objects_selectable = selectable;
    note(world, selectable ? "objects selectable" : "objects not selectable");
}

void set_hidden(World& world, Entity entity, bool hidden, std::string_view how) {
    touch(world, entity);
    changed(world);
    if (hidden) world.registry.emplace_or_replace<Hidden>(entity);
    else world.registry.remove<Hidden>(entity);
    note(world, std::string(hidden ? "hide " : "show ") + label(world, entity) + " (" + std::string(how) + ")");
}

void set_facing(World& world, Entity entity, Facing facing, std::string_view how) {
    touch(world, entity);
    changed(world);
    world.registry.emplace_or_replace<Faces>(entity, facing);
    char text[64];
    std::snprintf(text, sizeof text, "(%.3f, %.3f)", facing[0], facing[1]);
    note(world, "turn " + label(world, entity) + " to face " + text + " (" + std::string(how) + ")");
    const Kind kind = world.registry.get<Identity>(entity).kind;
    if (world.collision && (kind == Kind::person || kind == Kind::vehicle)) carry(world, entity);
}

void set_selectable(World& world, Entity entity, bool selectable) {
    touch(world, entity);
    changed(world);
    if (selectable) world.registry.emplace_or_replace<Selectable>(entity);
    else world.registry.remove<Selectable>(entity);
    note(world, "selectable " + label(world, entity) + (selectable ? ": yes" : ": no"));
}

const content::E4mEntryExit* gate(const World& world, bool exit, content::VehicleKind kind, std::int32_t type, Vec3 near) {
    // 500 is any type. The tutorial's only exit was saved without one, and its ambulance goes home.
    constexpr std::uint32_t never_written = 0xBAADF00D;
    for (const std::uint32_t wanted : {static_cast<std::uint32_t>(type), 500u, never_written}) {
        const content::E4mEntryExit* best = nullptr;
        double best2 = 0;
        for (const content::E4mEntryExit& point : world.gates) {
            if (point.exit != exit || point.kind != kind || point.vehicle_type != wanted) continue;
            const double d2 = distance2_xy(point.position, near);
            if (!best || (exit && d2 < best2)) {
                best = &point;
                best2 = d2;
            }
        }
        if (best) return best;
    }
    return nullptr;
}

void set_money(World& world, std::int64_t money, std::string_view why) {
    changed(world);
    if (world.journal && !world.journal->money) world.journal->money = world.money;
    note(world, "money " + std::to_string(world.money) + " -> " + std::to_string(money) + ": " + std::string(why));
    world.money = money;
}

void place(World& world, Entity entity, Vec3 at) {
    touch(world, entity);
    changed(world);
    world.registry.get<Position>(entity).value = at;
    if (const Cabin* cabin = world.registry.try_get<Cabin>(entity)) {
        for (const std::vector<Entity>* seated : {&cabin->passengers, &cabin->transports, &cabin->squad}) {
            for (const Entity occupant : *seated) {
                touch(world, occupant);
                world.registry.get<Position>(occupant).value = at;
            }
        }
    }
    if (world.collision) carry(world, entity);
    note(world, "place " + label(world, entity) + " at " + text(at));
}

void assign_command(World& world, Entity entity, std::string_view command) {
    touch(world, entity);
    changed(world);
    const std::string wanted = lower(command);
    auto& names = world.registry.get_or_emplace<Commands>(entity).names;
    const bool held = std::ranges::any_of(names, [&](const std::string& name) { return lower(name) == wanted; });
    if (!held) names.emplace_back(command);
    note(world, "assign " + std::string(command) + " to " + label(world, entity) + (held ? ": held already" : ""));
}

void remove_command(World& world, Entity entity, std::string_view command) {
    touch(world, entity);
    changed(world);
    const std::string wanted = lower(command);
    std::size_t removed = 0;
    if (auto* held = world.registry.try_get<Commands>(entity)) {
        removed = std::erase_if(held->names, [&](const std::string& name) { return lower(name) == wanted; });
        if (held->names.empty()) world.registry.erase<Commands>(entity);
    }
    note(world, "remove command " + std::string(command) + " from " + label(world, entity) + (removed == 0 ? ": not held" : ""));
}

namespace {
// Whether a person stands within enter_reach of a point in x and y.
bool within_reach(const World& world, Entity person, Vec3 point) {
    const double reach2 = static_cast<double>(world.enter_reach) * world.enter_reach;
    return distance2_xy(world.registry.get<Position>(person).value, point) <= reach2;
}

// Why a person cannot reach a vehicle's doors from where it stands: farther than enter_reach
// from every door point and from the side a move to any door leads to; else nothing.
std::string door_refusal(const World& world, Entity person, Entity vehicle) {
    const Vec3 at = world.registry.get<Position>(person).value;
    const double reach2 = static_cast<double>(world.enter_reach) * world.enter_reach;
    bool near = distance2_xy(door_point(world, vehicle, DoorKind::any, at), at) <= reach2;
    for (const Door* door : doors_of(world, vehicle, DoorKind::any)) near = near || distance2_xy(beside(world, vehicle, *door), at) <= reach2;
    if (near) return {};
    char reach[32];
    std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
    return label(world, person) + " stands farther than " + reach + " from every door of " + label(world, vehicle);
}

// Why a person cannot get into a vehicle now, or nothing.
std::string enter_refusal(const World& world, Entity person, const Action& action) {
    if (!alive(world, action.object)) return "its vehicle " + action.object_label + " was deleted";
    const Holding* holding = world.registry.try_get<Holding>(person);
    std::string refused = seat_refusal(world, person, action.object, false);
    if (refused.empty() && holding) refused = seat_refusal(world, holding->person, action.object, true);
    if (refused.empty() && moving(world, action.object)) refused = label(world, action.object) + " is moving";
    if (refused.empty()) refused = door_refusal(world, person, action.object);
    return refused;
}

// Seats a person as a passenger; one carrying or leading someone takes that one along as a
// transport, as Data's EnterCar checks a free transport seat for it (chosen, probe 34).
void enter(World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    const Holding* holding = world.registry.try_get<Holding>(person);
    const std::string how = "action " + std::to_string(action.id);
    if (holding) {
        const Entity held = holding->person;
        release(world, person, "taken into " + label(world, action.object));
        seat(world, held, action.object, true, how + " by " + who);
    }
    seat(world, person, action.object, false, how);
}

// Why a person cannot be lifted now, or nothing: it must be within enter_reach, held by no one, in
// no vehicle and not blocked, and the lifter must hold no one and sit in no vehicle (chosen
// without evidence, probe 34).
std::string lift_refusal(const World& world, Entity lifter, const Action& action) {
    const std::string who = label(world, lifter);
    const Entity person = action.object;
    std::string refused;
    if (!alive(world, person)) refused = "its person " + action.object_label + " was deleted";
    else if (world.registry.get<Identity>(person).kind != Kind::person) refused = label(world, person) + " is not a person";
    else if (const Held* held = world.registry.try_get<Held>(person)) refused = label(world, person) + " is held by " + label(world, held->by);
    else if (const Inside* inside = world.registry.try_get<Inside>(person)) refused = label(world, person) + " is inside " + label(world, inside->vehicle);
    else if (const Flags* flags = world.registry.try_get<Flags>(person); flags && (flags->bits & blocked_flag)) refused = label(world, person) + " is blocked";
    else if (const std::optional<Entity> wreck = enclosing(world, person)) refused = label(world, person) + " is enclosed in " + label(world, *wreck);
    else if (world.registry.all_of<Holding>(lifter)) refused = who + " holds " + label(world, world.registry.get<Holding>(lifter).person);
    else if (const Pulling* pulling = world.registry.try_get<Pulling>(lifter)) refused = who + " pulls " + label(world, pulling->object);
    else if (const Inside* inside = world.registry.try_get<Inside>(lifter)) refused = who + " is inside " + label(world, inside->vehicle);
    else if (!within_reach(world, lifter, world.registry.get<Position>(person).value)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        refused = who + " stands farther than " + reach + " from " + label(world, person);
    }
    return refused;
}

void lift(World& world, Entity lifter, const Action& action) {
    if (const std::string refused = lift_refusal(world, lifter, action); !refused.empty()) {
        note(world, std::string(type_names[static_cast<int>(action.type)]) + " " + action.object_label + " by " + label(world, lifter) + " refused: " + refused);
        return;
    }
    hold(world, lifter, action.object, false, "action " + std::to_string(action.id));
}

// A person picks up a person as it lifts one. A vehicle takes a person into a transport seat, as
// Data's PickUp has the fire boat take drowning persons while it has a free transport seat, from
// within enter_reach of its origin; picking up anything else is not implemented and refused
// (chosen without evidence, probe 38).
void pick_up(World& world, Entity owner, const Action& action) {
    const std::string who = label(world, owner);
    if (world.registry.get<Identity>(owner).kind != Kind::vehicle) {
        lift(world, owner, action);
        return;
    }
    const Entity person = action.object;
    std::string refused;
    if (!alive(world, person)) refused = "its person " + action.object_label + " was deleted";
    else if (world.registry.get<Identity>(person).kind != Kind::person) refused = "picking up " + label(world, person) + ", which is not a person, is not implemented";
    else if (const Held* held = world.registry.try_get<Held>(person)) refused = label(world, person) + " is held by " + label(world, held->by);
    else refused = seat_refusal(world, person, owner, true);
    if (refused.empty() && !within_reach(world, owner, world.registry.get<Position>(person).value)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        refused = who + " stands farther than " + reach + " from " + label(world, person);
    }
    if (!refused.empty()) {
        note(world, "pick up " + action.object_label + " by " + who + " refused: " + refused);
        return;
    }
    seat(world, person, owner, true, "action " + std::to_string(action.id) + ", picked up");
}

// Puts down the person a person carries, where it stands; one leading an arrested person, or
// holding no one, puts down nothing.
void put_down(World& world, Entity owner, const Action& action, std::string_view verb) {
    const Holding* holding = world.registry.try_get<Holding>(owner);
    if (!holding || holding->arrested) {
        note(world, std::string(verb) + " " + label(world, owner) + ": it carries no one");
        return;
    }
    release(world, owner, std::string(verb) + ", action " + std::to_string(action.id));
}

// Why a person cannot take hold of an object now, or nothing (let_go in world.hpp states the rules).
std::string pull_refusal(const World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    const Entity object = action.object;
    std::string refused;
    if (!alive(world, object)) refused = "its object " + action.object_label + " was deleted";
    else if (world.registry.get<Identity>(object).kind != Kind::object) refused = label(world, object) + " is a person, vehicle or house";
    else if (const Pulled* pulled = world.registry.try_get<Pulled>(object)) refused = label(world, object) + " is pulled by " + label(world, pulled->by);
    else if (const Inside* inside = world.registry.try_get<Inside>(person)) refused = who + " is inside " + label(world, inside->vehicle);
    else if (const Holding* holding = world.registry.try_get<Holding>(person)) refused = who + " holds " + label(world, holding->person);
    else if (const Pulling* pulling = world.registry.try_get<Pulling>(person)) refused = who + " pulls " + label(world, pulling->object);
    else if (!within_reach(world, person, world.registry.get<Position>(object).value)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        refused = who + " stands farther than " + reach + " from " + label(world, object);
    }
    return refused;
}

void pull(World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    const Entity object = action.object;
    if (const std::string refused = pull_refusal(world, person, action); !refused.empty()) {
        note(world, "pull " + action.object_label + " by " + who + " refused: " + refused);
        return;
    }
    touch(world, person);
    touch(world, object);
    changed(world);
    const double apart = std::sqrt(distance2_xy(world.registry.get<Position>(person).value, world.registry.get<Position>(object).value));
    world.registry.emplace<Pulling>(person, object, static_cast<float>(apart));
    world.registry.emplace<Pulled>(object, person);
    note(world, "pull " + label(world, object) + " by " + who + " (action " + std::to_string(action.id) + ")");
    const Blocking* blocking = world.registry.try_get<Blocking>(object);
    if (!blocking) return;
    const Entity lying = blocking->person;
    world.registry.remove<Blocking>(object);
    if (!alive(world, lying)) return;
    const bool still = std::ranges::any_of(world.spawned, [&](Entity other) {
        const Blocking* on = world.registry.try_get<Blocking>(other);
        return on && on->person == lying;
    });
    Flags* flags = world.registry.try_get<Flags>(lying);
    if (still || !flags || !(flags->bits & blocked_flag)) {
        note(world, label(world, object) + " is off " + label(world, lying) + (still ? ", which another object still blocks" : ""));
        return;
    }
    touch(world, lying);
    world.registry.get<Flags>(lying).bits &= ~blocked_flag;
    note(world, "free " + label(world, lying) + " from under " + label(world, object) + " (action " + std::to_string(action.id) + ")");
}

// Puts the person a holder carries or leads into a vehicle's transport seat, the holder staying
// outside, from within enter_reach of a door of a vehicle that is not moving.
void load(World& world, Entity holder, const Action& action) {
    const std::string who = label(world, holder);
    const Holding* holding = world.registry.try_get<Holding>(holder);
    std::string refused;
    if (!holding) refused = who + " holds no one";
    else if (!alive(world, action.object)) refused = "its vehicle " + action.object_label + " was deleted";
    else refused = seat_refusal(world, holding->person, action.object, true);
    if (refused.empty() && moving(world, action.object)) refused = label(world, action.object) + " is moving";
    if (refused.empty()) refused = door_refusal(world, holder, action.object);
    if (!refused.empty()) {
        note(world, "put in " + action.object_label + " by " + who + " refused: " + refused);
        return;
    }
    const Entity person = holding->person;
    release(world, holder, "put into " + label(world, action.object));
    seat(world, person, action.object, true, "action " + std::to_string(action.id) + " by " + who);
}

// A tick of a move_to_point. Returns whether it is over: at its point, or once its time has run
// wherever that left it.
bool slide(World& world, Entity entity, const Action& action) {
    const auto straight = [&](Vec3 from) { return straight_route(RouteQuery{from, action.target, {}, {}, nullptr, nullptr, content::MoverClass::anything}); };
    const auto over = [&] {
        world.registry.emplace_or_replace<OwnSpeed>(entity, action.path_speed);
        return true;
    };
    if (action.remaining_ms > 0 && world.now_ms - action.started_ms >= action.remaining_ms) return over();
    Vec3& position = world.registry.get<Position>(entity).value;
    const Route line = straight(action.from);
    const double gain = static_cast<double>(action.path_speed) - action.speed;
    double made = line.length;
    if (action.remaining_ms > 0) {
        const double ticks = static_cast<double>(world.now_ms - action.started_ms) / static_cast<double>(world.step_ms) + 1;
        const double all = static_cast<double>(action.remaining_ms) / static_cast<double>(world.step_ms);
        const double evenly = action.speed * ticks;
        const double gained = gain * ticks * ticks / (2 * all);
        made = std::clamp(evenly + gained, 0.0, line.length);
    } else if (const double left = straight(position).length; left > 0) {
        const double speed = action.speed + gain * (1 - left / line.length);
        made = std::min(line.length - left + speed, line.length);
    }
    if (made < line.length) {
        const double fraction = made / line.length;
        for (std::size_t i = 0; i < 3; ++i) {
            const double moved = line.offset[i] * fraction;
            position[i] = static_cast<float>(line.from[i] + moved);
        }
    } else {
        position = line.to;
    }
    if (world.collision) carry(world, entity);
    return action.remaining_ms <= 0 && made >= line.length && over();
}

// A tick of an appear. Returns whether its object stands on the ground.
bool rise(World& world, Entity entity, const Action& action) {
    Vec3& position = world.registry.get<Position>(entity).value;
    const float ground = ground_height(world.navigation->heights, position[0], position[1]);
    const double up = static_cast<double>(action.path_speed) * static_cast<double>(world.step_ms) / 1000;
    position[2] = std::min(static_cast<float>(position[2] + up), ground);
    if (world.collision) carry(world, entity);
    return position[2] == ground;
}

// A tick of a person's way through a house's door, whatever stands in it. Returns whether it is
// through.
bool pass_door(World& world, Entity person, const Action& action) {
    Vec3& position = world.registry.get<Position>(person).value;
    const Route left = straight_route(RouteQuery{position, action.target, {}, {}, nullptr, nullptr, content::MoverClass::anything});
    const double step = tick_distance(world, order_speed(world, person));
    if (step >= left.length) {
        position = action.target;
    } else {
        for (std::size_t i = 0; i < 3; ++i) {
            const double moved = left.offset[i] * step / left.length;
            position[i] = static_cast<float>(left.from[i] + moved);
        }
    }
    if (world.collision) carry(world, person);
    return step >= left.length;
}

// Turns an object to face another. An object that had no facing has one from now on.
void turn(World& world, Entity entity, const Action& action) {
    if (!action.to_point && !alive(world, action.object)) {
        note(world, "turn " + label(world, entity) + ": its target " + action.object_label + " was deleted");
        return;
    }
    const Vec3 at = world.registry.get<Position>(entity).value, to = action.to_point ? action.target : world.registry.get<Position>(action.object).value;
    const std::array<double, 3> way{static_cast<double>(to[0]) - at[0], static_cast<double>(to[1]) - at[1], 0};
    Faces& faces = world.registry.get_or_emplace<Faces>(entity);
    if (const std::optional<Facing> along = facing_along(way)) faces.value = *along;
    char facing[64];
    std::snprintf(facing, sizeof facing, "(%.3f, %.3f)", faces.value[0], faces.value[1]);
    note(world, "turn " + label(world, entity) + " to face " + (action.to_point ? text(to) : label(world, action.object)) + ": " + facing);
    if (world.collision) carry(world, entity);
}

// Takes a tool from a vehicle, standing at its equipment door, or from another object, standing
// by its origin; the person puts away what it held. The giver keeps its tools, as many
// persons may take the same one (chosen without evidence, probe 32).
std::string equip_refusal(const World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    std::string refused;
    if (!alive(world, action.object)) refused = "its giver " + action.object_label + " was deleted";
    else if (const Inside* inside = world.registry.try_get<Inside>(person)) refused = who + " is inside " + label(world, inside->vehicle);
    else if (const Flags* flags = world.registry.try_get<Flags>(action.object); !flags || !(flags->bits & holds(action.tool))) {
        refused = label(world, action.object) + " holds no " + tool_names[static_cast<int>(action.tool)];
    } else {
        const bool door = world.registry.all_of<Cabin>(action.object);
        const Vec3 at = door ? door_point(world, action.object, DoorKind::equipment, world.registry.get<Position>(person).value) : world.registry.get<Position>(action.object).value;
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        if (!within_reach(world, person, at)) refused = who + " stands farther than " + reach + " from " + (door ? "the equipment door of " : "") + label(world, action.object);
    }
    return refused;
}

void equip(World& world, Entity person, const Action& action) {
    set_tool(world, person, action.tool, "from " + label(world, action.object) + ", action " + std::to_string(action.id));
}

void unequip(World& world, Entity person, const Action& action) { set_tool(world, person, Tool::none, "action " + std::to_string(action.id)); }

// Starts a treatment, which classifies the patient at once. Its life goes on draining. Refused,
// traced, unless the patient is an injured person alive, treated by no one else, held by no one,
// outside any vehicle and within enter_reach of the doctor.
bool start_treatment(World& world, Entity doctor, const Action& action) {
    const std::string who = label(world, doctor);
    const Entity patient = action.object;
    std::string refused;
    const Traits* traits = alive(world, patient) ? world.registry.try_get<Traits>(patient) : nullptr;
    if (!alive(world, patient)) refused = "its patient " + action.object_label + " was deleted";
    else if (!traits || !traits->injured) refused = label(world, patient) + " is not injured";
    else if (traits->dead) refused = label(world, patient) + " is dead";
    else if (const Inside* inside = world.registry.try_get<Inside>(patient)) refused = label(world, patient) + " is inside " + label(world, inside->vehicle);
    else if (const Held* held = world.registry.try_get<Held>(patient)) refused = label(world, patient) + " is held by " + label(world, held->by);
    else if (const std::optional<Entity> wreck = enclosing(world, patient)) refused = label(world, patient) + " is enclosed in " + label(world, *wreck);
    else if (!within_reach(world, doctor, world.registry.get<Position>(patient).value)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        refused = who + " stands farther than " + reach + " from " + label(world, patient);
    } else {
        for (const Entity other : world.spawned) {
            const auto* actions = world.registry.try_get<Actions>(other);
            const Action* first = actions ? &actions->queue.front() : nullptr;
            if (other != doctor && first && first->started && first->type == Action::Type::heal && first->object == patient) refused = label(world, other) + " treats it";
        }
    }
    if (!refused.empty()) {
        note(world, "treat " + action.object_label + " by " + who + " refused: " + refused);
        return false;
    }
    touch(world, patient);
    changed(world);
    Traits& treated = world.registry.get<Traits>(patient);
    treated.classified = true;
    char state[96];
    std::snprintf(state, sizeof state, "life %.2f, gain %.2f a second", treated.life, treated.gain);
    note(world, "treat " + label(world, patient) + " by " + who + " (action " + std::to_string(action.id) + "): " + state);
    return true;
}

// A tick of treatment: once lengths::treat has passed the patient gains gain a second, up to
// max_life, besides what it loses. An ordered treatment goes on until another order ends it; one
// the doctor began by itself (flag) ends at full life, and the doctor then looks for the next
// patient at once, both as on the original. Either ends, traced, once the patient is deleted,
// dead, held or in a vehicle.
bool treat(World& world, Entity doctor, const Action& action) {
    const Entity patient = action.object;
    std::string stopped;
    if (!alive(world, patient)) stopped = "its patient " + action.object_label + " was deleted";
    else if (world.registry.get<Traits>(patient).dead) stopped = label(world, patient) + " is dead";
    else if (const Inside* inside = world.registry.try_get<Inside>(patient)) stopped = label(world, patient) + " is inside " + label(world, inside->vehicle);
    else if (const Held* held = world.registry.try_get<Held>(patient)) stopped = label(world, patient) + " is held by " + label(world, held->by);
    if (!stopped.empty()) {
        note(world, "stop " + label(world, doctor) + " action " + std::to_string(action.id) + ": " + stopped);
        return true;
    }
    if (world.now_ms - action.started_ms <= lengths::treat) return false;
    touch(world, patient);
    Traits& traits = world.registry.get<Traits>(patient);
    const double gained = static_cast<double>(traits.gain) * (traits.life < 0 ? treat_gain_below : 1) * static_cast<double>(world.step_ms) / 1000;
    const double life = static_cast<double>(traits.life) + gained;
    traits.life = life >= world.max_life ? world.max_life : static_cast<float>(life);
    if (!action.flag || life < world.max_life) return false;
    traits.stabilised = true;
    note(world, label(world, patient) + " has full life; " + label(world, doctor) + " is done (action " + std::to_string(action.id) + ")");
    world.registry.get<Traits>(doctor).busy_ms = world.now_ms - idle_doctor_ms;
    return true;
}

// Why an officer cannot arrest a person now, or nothing: the person must be alive, uninjured,
// not arrested, held by no one and outside any vehicle, and the officer free and within
// enter_reach of it.
std::string arrest_refusal(const World& world, Entity officer, const Action& action) {
    const std::string who = label(world, officer);
    const Entity person = action.object;
    if (!alive(world, person)) return "its person " + action.object_label + " was deleted";
    const Traits* traits = world.registry.try_get<Traits>(person);
    if (!traits) return label(world, person) + " is not a person";
    if (traits->injured) return label(world, person) + " is injured";
    if (traits->arrested) return label(world, person) + " is arrested already";
    if (const Held* held = world.registry.try_get<Held>(person)) return label(world, person) + " is held by " + label(world, held->by);
    if (const Inside* inside = world.registry.try_get<Inside>(person)) return label(world, person) + " is inside " + label(world, inside->vehicle);
    if (world.registry.all_of<Holding>(officer)) return who + " holds " + label(world, world.registry.get<Holding>(officer).person);
    if (const Inside* inside = world.registry.try_get<Inside>(officer)) return who + " is inside " + label(world, inside->vehicle);
    if (!within_reach(world, officer, world.registry.get<Position>(person).value)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        return who + " stands farther than " + reach + " from " + label(world, person);
    }
    return {};
}

// An arrest runs lengths::arrest; at its end the officer leads the person, and it is arrested
// from then on, as on the original (inventory section 8, first probe run). The person is free
// meanwhile and is arrested only if it still can be (chosen without evidence, probe 34).
void complete_arrest(World& world, Entity officer, const Action& action) {
    if (const std::string refused = arrest_refusal(world, officer, action); !refused.empty()) {
        note(world, "arrest " + action.object_label + " by " + label(world, officer) + " failed: " + refused);
        return;
    }
    hold(world, officer, action.object, true, "action " + std::to_string(action.id));
    touch(world, action.object);
    world.registry.get<Traits>(action.object).arrested = true;
}

// Why a person cannot use its tool on a vehicle now, or nothing: it must hold the tool and stand
// within enter_reach of the vehicle's passenger door, where the shears cut (chosen without
// evidence, probe 32).
std::string use_refusal(const World& world, Entity person, const Action& action) {
    const std::string who = label(world, person);
    if (!alive(world, action.object)) return "its target " + action.object_label + " was deleted";
    if (world.registry.get<Traits>(person).tool != action.tool) return who + " holds no " + tool_names[static_cast<int>(action.tool)];
    // A hose is joined to a hydrant, or taken off the one it is joined to, from within enter_reach
    // of the hydrant; on a vehicle, of the free connector nearest the person, or of the one it is
    // joined to (chosen without evidence, probe 35).
    if (action.tool == Tool::hose) {
        const Hose* hose = world.registry.try_get<Hose>(person);
        const Hose* used = world.registry.try_get<Hose>(action.object);
        if (hose && hose->other != action.object) return who + "'s hose is joined to " + label(world, hose->other);
        if (!hose && used) return label(world, action.object) + " is in use";
        if (world.registry.all_of<Cabin>(action.object)) {
            if (!hose && !connector_free(world, action.object)) return label(world, action.object) + " has no free connector";
            const Vec3 at = world.registry.get<Position>(person).value;
            const std::optional<std::size_t> joined = used_connector(world, action.object, person);
            const Vec3 point = joined ? connector_point(world, action.object, *joined) : door_point(world, action.object, DoorKind::connector, at);
            if (within_reach(world, person, point)) return {};
            char reach[32];
            std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
            return who + " stands farther than " + reach + " from a connector of " + label(world, action.object);
        }
        if (!within_reach(world, person, world.registry.get<Position>(action.object).value)) {
            char reach[32];
            std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
            return who + " stands farther than " + reach + " from " + label(world, action.object);
        }
        return {};
    }
    const Vec3 door = door_point(world, action.object, DoorKind::passenger, world.registry.get<Position>(person).value);
    if (!within_reach(world, person, door)) {
        char reach[32];
        std::snprintf(reach, sizeof reach, "%.0f", world.enter_reach);
        return who + " stands farther than " + reach + " from the passenger door of " + label(world, action.object);
    }
    return {};
}

// The shears used on a vehicle that encloses a person free it: the vehicle loses
// OF_PERSON_ENCLOSED and the person stands at its passenger door.
void complete_use(World& world, Entity person, const Action& action) {
    if (const std::string refused = use_refusal(world, person, action); !refused.empty()) {
        note(world, "use " + action.object_label + " by " + label(world, person) + " failed: " + refused);
        return;
    }
    if (action.tool == Tool::hose) {
        if (world.registry.all_of<Hose>(person)) disconnect_hose(world, person, "taken off by action " + std::to_string(action.id));
        else connect_hose(world, person, action.object, "action " + std::to_string(action.id));
        return;
    }
    if (!encloses(world, action.object)) {
        note(world, "use " + label(world, action.object) + " by " + label(world, person) + ": it encloses no one");
        return;
    }
    const Entity freed = world.registry.get<Enclosing>(action.object).person;
    touch(world, action.object);
    changed(world);
    world.registry.get<Flags>(action.object).bits &= ~enclosed_flag;
    world.registry.remove<Enclosing>(action.object);
    note(world, "free " + label(world, freed) + " from " + label(world, action.object) + " (action " + std::to_string(action.id) + ")");
    place(world, freed, door_point(world, action.object, DoorKind::passenger, world.registry.get<Position>(person).value));
}

// A tick of an injured person's life draining: below no life by half as much, until it dies at
// death_life, or, carried, below no life.
void drain(World& world, Entity person, Traits& traits) {
    touch(world, person);
    const double lost = static_cast<double>(traits.drain) * static_cast<double>(world.step_ms) / (traits.life < 0 ? 2000 : 1000);
    traits.life = static_cast<float>(static_cast<double>(traits.life) - lost);
    if (traits.life > (world.registry.all_of<Held>(person) ? 0 : death_life)) return;
    traits.dead = true;
    count_harm(world, person, true);
    note(world, "die " + label(world, person));
}
}

void hold(World& world, Entity holder, Entity person, bool arrested, std::string_view how) {
    touch(world, holder);
    touch(world, person);
    changed(world);
    clear_actions(world, person);
    world.registry.emplace_or_replace<Holding>(holder, person, arrested);
    world.registry.emplace_or_replace<Held>(person, holder, arrested);
    world.registry.remove<Waiting>(person);
    if (!arrested) world.registry.get<Position>(person).value = world.registry.get<Position>(holder).value;
    if (world.collision) carry(world, person);
    note(world, std::string(arrested ? "lead " : "carry ") + label(world, person) + " by " + label(world, holder) + " (" + std::string(how) + ")");
}

void release(World& world, Entity holder, std::string_view why) {
    const Entity person = world.registry.get<Holding>(holder).person;
    touch(world, holder);
    touch(world, person);
    changed(world);
    world.registry.remove<Holding>(holder);
    world.registry.remove<Held>(person);
    note(world, "release " + label(world, person) + " from " + label(world, holder) + ": " + std::string(why));
}

void let_go(World& world, Entity person, std::string_view why) {
    const Entity object = world.registry.get<Pulling>(person).object;
    touch(world, person);
    touch(world, object);
    changed(world);
    world.registry.remove<Pulling>(person);
    world.registry.remove<Pulled>(object);
    note(world, "let go of " + label(world, object) + " by " + label(world, person) + ": " + std::string(why));
}

bool lies_on(const World& world, Entity object) {
    const Blocking* blocking = world.registry.try_get<Blocking>(object);
    return blocking && alive(world, blocking->person);
}

void set_highlighted(World& world, Entity entity, bool highlighted) {
    if (world.registry.all_of<Highlighted>(entity) == highlighted) return;
    touch(world, entity);
    changed(world);
    if (highlighted) world.registry.emplace<Highlighted>(entity);
    else world.registry.remove<Highlighted>(entity);
    note(world, std::string(highlighted ? "highlight " : "take the highlight off ") + label(world, entity));
}

void set_animation(World& world, Entity person, std::string_view name) {
    touch(world, person);
    changed(world);
    if (name.empty() || name == "none") world.registry.remove<Animated>(person);
    else world.registry.emplace_or_replace<Animated>(person, std::string(name));
}

bool lights_on(const World& world, Entity entity, bool blue) {
    const Lights* lights = world.registry.try_get<Lights>(entity);
    return lights && (blue ? lights->blue : lights->special);
}

void switch_lights(World& world, Entity entity, bool blue, bool on, std::string_view by) {
    if (lights_on(world, entity, blue) == on) return;
    touch(world, entity);
    changed(world);
    Lights& lights = world.registry.get_or_emplace<Lights>(entity);
    (blue ? lights.blue : lights.special) = on;
    if (!lights.blue && !lights.special) world.registry.remove<Lights>(entity);
    note(world, std::string(blue ? "blue" : "special") + " lights of " + label(world, entity) + (on ? " switched on" : " switched off") + " by " + std::string(by));
}

void set_escape_path(World& world, Entity person, std::uint32_t path) {
    touch(world, person);
    changed(world);
    EscapePath& escape = world.registry.get_or_emplace<EscapePath>(person);
    escape.path = path;
    note(world, "escape path of " + label(world, person) + " '" + world.navigation->paths[path].name + "'");
}

void set_fleeing(World& world, Entity person, bool fleeing) {
    EscapePath* escape = world.registry.try_get<EscapePath>(person);
    if (!escape) {
        note(world, std::string(fleeing ? "flee " : "stop fleeing ") + label(world, person) + ": it has no escape path");
        return;
    }
    touch(world, person);
    changed(world);
    escape = &world.registry.get<EscapePath>(person);
    escape->fleeing = fleeing;
    const std::uint32_t path = escape->path;
    if (!fleeing) {
        note(world, "stop fleeing " + label(world, person) + ": it runs on to the end of its path");
        return;
    }
    clear_actions(world, person);
    world.registry.emplace_or_replace<PathFollow>(person, join_path(*world.navigation, path, false, world.registry.get<Position>(person).value));
    note(world, "flee " + label(world, person) + " along '" + world.navigation->paths[path].name + "' from " + text(world.registry.get<Position>(person).value));
}

bool path_deletes(const World& world, std::uint32_t path) {
    const auto set = world.level.path_deletes.find(path);
    return set != world.level.path_deletes.end() ? set->second : world.navigation->paths[path].delete_at_end;
}

void set_path_deletes(World& world, std::uint32_t path, bool deletes) {
    touch_level(world);
    world.level.path_deletes[path] = deletes;
    note(world, "path '" + world.navigation->paths[path].name + "' " + (deletes ? "deletes" : "keeps") + " what reaches its end");
}

void count_harm(World& world, Entity person, bool death) {
    touch_level(world);
    if (!death) world.registry.remove<Animated>(person);
    const std::int32_t role = world.registry.get<Traits>(person).role;
    const std::size_t index = role >= 1 && role <= 5 ? static_cast<std::size_t>(role) : 0;
    ++(death ? world.level.deaths : world.level.injuries)[index];
    world.harmed.emplace_back(person, death);
}

namespace {
// The next number, 0 to 32767, of C's rand as Microsoft's runtime computes it.
std::int32_t draw(std::uint32_t& state) {
    state = state * 214013u + 2531011u;
    return static_cast<std::int32_t>((state >> 16) & 0x7fff);
}

}

std::int64_t draw_below(World& world, std::int64_t most) { return draw(world.level.path_rand_state) * most / 0x8000; }

std::int32_t next_rand(World& world) {
    touch_level(world);
    return draw(world.level.rand_state);
}

void hold_back(World& world, Entity person) { push(world, person, Insert::append, Action{.type = Action::Type::wait, .remaining_ms = draw_below(world, 4000)}); }

void set_tool(World& world, Entity person, Tool tool, std::string_view how) {
    touch(world, person);
    changed(world);
    // A hose put away comes off its hydrant.
    if (tool != Tool::hose && world.registry.all_of<Hose>(person)) disconnect_hose(world, person, "it put the hose away");
    Tool& held = world.registry.get<Traits>(person).tool;
    const std::string was = tool_names[static_cast<int>(held)];
    held = tool;
    if (tool == Tool::none) note(world, "unequip " + label(world, person) + ": " + was + " (" + std::string(how) + ")");
    else note(world, "equip " + label(world, person) + " with " + tool_names[static_cast<int>(tool)] + " (" + std::string(how) + ")");
}

namespace {
// Starts an entity's first action if it waits to (advance states the rules).
void start_action(World& world, Entity entity) {
    auto* actions = world.registry.try_get<Actions>(entity);
    if (!actions || actions->queue.front().started) return;
    Action& action = actions->queue.front();
    action.started = true;
    action.started_ms = world.now_ms;
    action.from = world.registry.get<Position>(entity).value;
    const bool quiet = std::exchange(action.quiet, false);
    const std::string who = label(world, entity) + " action " + std::to_string(action.id);
    // The original calls no OnPreAction for an action that replaced a running one. A move is told
    // of once its target is found.
    if (!quiet && action.type != Action::Type::move) tell(world, entity, action, ActionEvent::What::started);
    const auto end = [&](ActionEvent::What what = ActionEvent::What::finished) {
        tell(world, entity, action, what);
        Action done = std::move(action);
        actions->queue.pop_front();
        if (actions->queue.empty()) world.registry.erase<Actions>(entity);
        return done;
    };
    // An occupant does not walk, nor does one carried or led.
    const auto held_still = [&]() -> std::string {
        if (const Inside* inside = world.registry.try_get<Inside>(entity)) return "it is inside " + label(world, inside->vehicle);
        if (const Held* held = world.registry.try_get<Held>(entity)) return std::string("it is ") + (held->arrested ? "led" : "carried") + " by " + label(world, held->by);
        return {};
    };
    if (action.type == Action::Type::move) {
        // A move to a door finds its target now, from where the vehicle stands (chosen without
        // evidence, probe 30).
        std::string failure = held_still();
        if (failure.empty() && action.door && !alive(world, action.object)) failure = "its target " + action.object_label + " was deleted";
        // A return to base drives to the exit for the vehicle's kind and type nearest it.
        if (action.home && failure.empty()) {
            constexpr const char* kinds[]{"ground", "sea", "air"};
            const Cabin* cabin = world.registry.try_get<Cabin>(entity);
            const content::E4mEntryExit* exit = cabin ? gate(world, true, cabin->gate, cabin->type, action.from) : nullptr;
            if (!cabin) failure = "it is not a vehicle";
            else if (!exit) failure = "the map has no exit for " + std::string(kinds[static_cast<int>(cabin->gate)]) + " vehicles of type " + std::to_string(cabin->type);
            else action.target = exit->position;
            if (failure.empty()) switch_lights(world, entity, true, false, "its return to base");
        }
        if (!failure.empty()) {
            note(world, "fail " + who + " move: " + failure);
            if (!quiet) tell(world, entity, action, ActionEvent::What::started);
            end();
            return;
        }
        if (action.door) action.target = door_point(world, action.object, *action.door, action.from);
        if (!quiet) tell(world, entity, action, ActionEvent::What::started);
        // One that walks or drives over the ground ends on it, whatever height its order gave: the
        // fields the tutorial sends units to hang 500 units up. Others do if they end near it.
        if (world.navigation && !world.navigation->heights.values.empty()) {
            const float z = ground_height(world.navigation->heights, action.target[0], action.target[1]);
            if (query_for(world, entity, action).walk || std::abs(action.target[2] - z) <= ground_snap) action.target[2] = z;
        }
        if (!action.home && !action.straight) action.target = free_target(world, entity, action.target);
        if (!quiet) note(world, "start " + who + " move from " + text(action.from) + " to " + text(action.target));
        world.registry.remove<Waiting>(entity);
        action.next = 0;
        action.pace = 0;
        action.speed = action.path_speed > 0 ? static_cast<float>(static_cast<double>(action.path_speed) * world.path_speed_unit) : order_speed(world, entity);
        action.requested = ask_route(world, entity, action);
        return;
    }
    if (action.type == Action::Type::use_path) {
        // From the point of the path it would make for if the map placed it there, as
        // SetObjectPath sets an object on its path. An occupant or a person carried does not go
        // (chosen without evidence, probe 50).
        if (const std::string failure = held_still(); !failure.empty()) {
            note(world, "fail " + who + " use path: " + failure);
            end();
            return;
        }
        const PathFollow along = join_path(*world.navigation, action.path, world.registry.get<Identity>(entity).kind == Kind::vehicle, action.from);
        action.path_next = along.next;
        action.path_reverse = along.reverse;
        if (!quiet) tell(world, entity, action, ActionEvent::What::finished);
    }
    if (!quiet) note(world, "start " + who + " " + describe(action));
    const auto refuse = [&](const std::string& what, const std::string& by, const std::string& why) {
        note(world, what + (action.object_label.empty() ? "" : " " + action.object_label) + by + " refused: " + why);
        // On the original an action refused so starts and is aborted in one tick.
        end(ActionEvent::What::aborted);
    };
    const std::string by = " by " + label(world, entity);
    switch (action.type) {
    case Action::Type::wait:
    case Action::Type::use_path:
    case Action::Type::nop:
    case Action::Type::interrupt_anim: return;
    case Action::Type::move_to_point: {
        const OwnSpeed* own = world.registry.try_get<OwnSpeed>(entity);
        action.speed = own ? own->value : world.registry.get<Identity>(entity).kind == Kind::vehicle ? 15.0f : 10.0f;
        if (slide(world, entity, action)) end();
        return;
    }
    case Action::Type::execute: {
        // Its command runs while it is the current action, and it ends when the command returns:
        // the original calls OnPreAction, the command's PushActions and OnPostAction in one tick,
        // the action still in the list meanwhile. The command may change or remove the queue, so
        // it gets a copy.
        if (!world.execute) throw std::logic_error("an execute action started in a world without a session to issue its command");
        const Action running = action;
        world.execute(entity, running);
        if (!alive(world, entity)) return;
        auto* left = world.registry.try_get<Actions>(entity);
        if (!left) return;
        const auto found = std::ranges::find(left->queue, running.id, &Action::id);
        if (found == left->queue.end()) return;
        note(world, "finish " + who + " execute");
        tell(world, entity, *found, ActionEvent::What::finished);
        left->queue.erase(found);
        if (left->queue.empty()) world.registry.erase<Actions>(entity);
        return;
    }
    case Action::Type::heal:
        if (!start_treatment(world, entity, action)) end();
        return;
    case Action::Type::use:
        if (const std::string refused = use_refusal(world, entity, action); !refused.empty()) {
            note(world, "use " + action.object_label + by + " refused: " + refused);
            end();
        }
        return;
    case Action::Type::extinguish:
    case Action::Type::cool:
        if (const std::string refused = spray_refusal(world, entity, action); !refused.empty()) {
            note(world, std::string(type_names[static_cast<int>(action.type)]) + " " + action.object_label + by + " refused: " + refused);
            end();
        } else {
            world.fire_idle = false;
        }
        return;
    case Action::Type::shoot:
        if (!start_shooting(world, entity, action)) end();
        return;
    case Action::Type::fight:
        if (!start_fight(world, entity, action)) end();
        return;
    case Action::Type::scout:
        if (alive(world, action.object)) show_ceiling(world, action.object, false);
        return;
    case Action::Type::throw_stone:
    case Action::Type::press:
    case Action::Type::throw_tool: return;
    case Action::Type::enter_house:
    case Action::Type::leave_house:
        if (const std::string held = held_still(); !held.empty() || !alive(world, action.object)) refuse(type_names[static_cast<int>(action.type)], by, held.empty() ? "it was deleted" : held);
        return;
    case Action::Type::appear:
        if (rise(world, entity, action)) end();
        return;
    case Action::Type::arrest:
        action.remaining_ms = lengths::arrest;
        if (const std::string refused = arrest_refusal(world, entity, action); !refused.empty()) {
            note(world, "arrest " + action.object_label + by + " refused: " + refused);
            end();
        }
        return;
    case Action::Type::enter:
        action.remaining_ms = lengths::enter;
        if (const std::string refused = enter_refusal(world, entity, action); !refused.empty()) {
            note(world, "enter " + label(world, entity) + " refused: " + refused);
            end(ActionEvent::What::aborted);
        }
        return;
    case Action::Type::leave:
        action.remaining_ms = lengths::enter;
        if (!world.registry.all_of<Inside>(entity)) {
            note(world, "leave " + label(world, entity) + ": it is inside no vehicle");
            end();
        }
        return;
    case Action::Type::lift:
        action.remaining_ms = lengths::lift;
        if (const std::string refused = lift_refusal(world, entity, action); !refused.empty()) refuse("lift", by, refused);
        return;
    case Action::Type::equip:
        action.remaining_ms = lengths::equip;
        if (const std::string refused = equip_refusal(world, entity, action); !refused.empty()) {
            note(world, "equip " + label(world, entity) + " refused: " + refused);
            end();
        }
        return;
    case Action::Type::pull:
        action.remaining_ms = lengths::pull;
        if (const std::string refused = pull_refusal(world, entity, action); !refused.empty()) {
            note(world, "pull " + action.object_label + by + " refused: " + refused);
            end();
        }
        return;
    case Action::Type::turn:
        if (action.remaining_ms > 0) return;
        break;
    default: break;
    }
    // The others end here.
    const Action done = end();
    switch (done.type) {
    case Action::Type::delete_owner: remove_object(world, entity); break;
    case Action::Type::turn: turn(world, entity, done); break;
    case Action::Type::unequip: unequip(world, entity, done); break;
    case Action::Type::switch_anim:
        if (world.registry.all_of<Traits>(entity)) set_animation(world, entity, done.command);
        break;
    case Action::Type::load: load(world, entity, done); break;
    case Action::Type::show_hide: set_hidden(world, entity, !done.flag, "action " + std::to_string(done.id)); break;
    case Action::Type::put_in_base:
        if (!std::ranges::contains(world.leaving, entity)) world.leaving.push_back(entity);
        note(world, "put " + label(world, entity) + " in base: it leaves the map at the next tick boundary");
        break;
    case Action::Type::pick_up: pick_up(world, entity, done); break;
    case Action::Type::stop_pull:
        if (world.registry.all_of<Pulling>(entity)) let_go(world, entity, "action " + std::to_string(done.id));
        else note(world, "stop pulling " + label(world, entity) + ": it pulls nothing");
        break;
    case Action::Type::aim:
    case Action::Type::end_aim:
    case Action::Type::draw: handle_weapon(world, entity, done); break;
    case Action::Type::drop: put_down(world, entity, done, "drop"); break;
    case Action::Type::unload: put_down(world, entity, done, "unload"); break;
    case Action::Type::check_connector:
        if (alive(world, done.object) && (connector_free(world, done.object) || used_connector(world, done.object, entity))) break;
        note(world, "check " + done.object_label + by + ": no free connector, so its next actions go");
        clear_actions(world, entity);
        break;
    default: break;
    }
}

// The work of an enter, leave, lift, equip or pull that has run until its point for it, or an end
// before that when it can no longer be done. Returns whether the action is over.
bool act(World& world, Entity entity, Action& action, ActionEvent::What& ended) {
    const std::int64_t ran = world.now_ms - action.started_ms;
    if (!action.applied) {
        std::int64_t at = lengths::equip;
        std::string refused;
        switch (action.type) {
        case Action::Type::enter:
            at = lengths::entered;
            refused = enter_refusal(world, entity, action);
            break;
        case Action::Type::leave:
            at = lengths::entered;
            if (!world.registry.all_of<Inside>(entity)) refused = "it is inside no vehicle";
            break;
        case Action::Type::lift:
            at = lengths::lifted;
            refused = lift_refusal(world, entity, action);
            break;
        case Action::Type::pull:
            at = lengths::pulled;
            refused = pull_refusal(world, entity, action);
            break;
        default: refused = equip_refusal(world, entity, action); break;
        }
        if (!refused.empty()) {
            note(world, std::string(type_names[static_cast<int>(action.type)]) + " " + label(world, entity) + " stops: " + refused);
            ended = ActionEvent::What::aborted;
            return true;
        }
        if (ran < at) return false;
        action.applied = true;
        // Its work can remove actions of others, which moves this queue in the registry's storage.
        const Action doing = action;
        switch (doing.type) {
        case Action::Type::enter: enter(world, entity, doing); break;
        case Action::Type::leave: unseat(world, entity, "action " + std::to_string(doing.id)); break;
        case Action::Type::lift: lift(world, entity, doing); break;
        case Action::Type::pull: pull(world, entity, doing); break;
        default: equip(world, entity, doing); break;
        }
        return ran >= doing.remaining_ms;
    }
    return ran >= action.remaining_ms;
}
}

std::size_t apply_routes(World& world) {
    std::size_t failures = 0;
    for (const Entity entity : world.spawned) {
        Action* move = asking(world, entity);
        if (!move) continue;
        RouteRequest& request = *move->requested;
        // Requests go with their world's actions, so clear discards them first.
        if (request.generation != world.generation) throw std::logic_error("a route request outlived its world");
        if (request.topology != world.topology) {
            world.jobs->cancel(request.job);
            ++world.routes.discarded;
            note(world, "discard route for " + label(world, entity) + " action " + std::to_string(move->id) + ": the topology changed since it was asked for; asking again");
            request = ask_route(world, entity, *move);
        }
        try {
            world.jobs->wait(request.job);
            move->route = std::move(request.route);
        } catch (const std::exception& error) {
            note(world, "error route for " + label(world, entity) + " action " + std::to_string(move->id) + ": " + error.what());
            ++failures;
        }
        move->requested.reset();
        if (!move->route) continue;
        const Route& route = *move->route;
        if (!route.failure.empty()) {
            // Ends where it stands, so that the next action starts (chosen without evidence, probe 23).
            ++world.routes.failed;
            note(world, "fail " + label(world, entity) + " action " + std::to_string(move->id) + " move: no route to " + text(move->target) + ": " + route.failure);
            tell(world, entity, *move, ActionEvent::What::finished);
            auto& actions = world.registry.get<Actions>(entity).queue;
            actions.pop_front();
            if (actions.empty()) world.registry.erase<Actions>(entity);
            continue;
        }
        if (route.via.empty()) {
            ++world.routes.straight;
            continue;
        }
        if (route.by_street) {
            ++world.routes.by_street;
            world.routes.street_total += route.took;
            world.routes.street_worst = std::max(world.routes.street_worst, route.took);
        } else {
            ++world.routes.over_ground;
            world.routes.ground_total += route.took;
            world.routes.ground_worst = std::max(world.routes.ground_worst, route.took);
        }
        char length[32];
        std::snprintf(length, sizeof length, "%.2f", route.length);
        note(world, "route " + label(world, entity) + " action " + std::to_string(move->id) + (route.by_street ? " by street: " : " over the ground: ") +
                        std::to_string(route.via.size()) + " points, " + length + " units");
    }
    return failures;
}

namespace {
// An entity's tick: its current action progresses, and one that is done finishes; an object with
// no action follows its path. tried is set when the contact rule was applied to its step. Returns
// whether an action ended.
bool progress(World& world, Entity entity, bool& tried) {
    auto* actions = world.registry.try_get<Actions>(entity);
    if (!actions) {
        // Path following waits while the object has actions, and goes on from where it then
        // stands toward the point it made for (chosen without evidence, probe 21). A person
        // inside a vehicle follows no path until it gets out.
        // A coupled waggon goes where its train draws it.
        if (world.registry.any_of<Inside, Held, Coupled>(entity)) return false;
        auto* following = world.registry.try_get<PathFollow>(entity);
        if (!following) return false;
        const PathLine& line = world.navigation->paths[following->path];
        if (!follow(world, entity, *following, following->speed > 0 ? following->speed : line.speed, tried)) return false;
        // At the open end of a forward or backward path it stops following it, and the session
        // decides what it does there (path_events).
        world.path_events.emplace_back(entity, *following);
        world.registry.remove<PathFollow>(entity);
        return false;
    }
    if (!actions->queue.front().started) return false;
    Action& action = actions->queue.front();
    Vec3& position = world.registry.get<Position>(entity).value;
    bool done = false;
    ActionEvent::What ended = ActionEvent::What::finished;
    if (action.type == Action::Type::nop) return false;
    if (action.type == Action::Type::use_path) {
        // Its path's own speed unless it was given one.
        const PathLine& line = world.navigation->paths[action.path];
        PathFollow along{action.path, action.path_reverse, action.path_next};
        done = follow(world, entity, along, action.path_speed > 0 ? action.path_speed : line.speed, tried);
        action.path_next = along.next;
        action.path_reverse = along.reverse;
        if (done) world.path_events.emplace_back(entity, PathFollow{action.path, action.path_reverse, action.path_next, action.path_speed});
    } else if (action.type == Action::Type::move && action.route && (!action.route->via.empty() || action.straight)) {
        done = drive(world, entity, action, tried);
    } else if (action.type == Action::Type::move) {
        if (!action.route) return false;
        const Route& route = *action.route;
        const double travelled = static_cast<double>(action.speed) * (covered(world, entity, ++action.pace) * static_cast<double>(world.step_ms)) / 1000;
        done = travelled >= route.length;
        if (done) {
            position = route.to;
        } else {
            const double fraction = travelled / route.length;
            for (std::size_t i = 0; i < 3; ++i) {
                const double moved = route.offset[i] * fraction;
                position[i] = static_cast<float>(route.from[i] + moved);
            }
        }
    } else if (action.type == Action::Type::move_to_point) {
        done = slide(world, entity, action);
    } else if (action.type == Action::Type::appear) {
        done = rise(world, entity, action);
    } else if (action.type == Action::Type::enter_house || action.type == Action::Type::leave_house) {
        done = pass_door(world, entity, action);
    } else if (action.type == Action::Type::heal) {
        done = treat(world, entity, action);
        ended = ActionEvent::What::aborted;
    } else if (action.type == Action::Type::extinguish || action.type == Action::Type::cool) {
        done = spray_done(world, entity, action);
    } else if (action.type == Action::Type::shoot) {
        done = shooting_done(world, entity, action);
    } else if (action.type == Action::Type::fight) {
        done = fight_done(world, entity, action);
    } else if (action.type == Action::Type::enter || action.type == Action::Type::leave || action.type == Action::Type::lift || action.type == Action::Type::equip ||
               action.type == Action::Type::pull) {
        done = act(world, entity, action, ended);
    } else {
        done = world.now_ms - action.started_ms >= action.remaining_ms;
    }
    if (!done) return false;
    std::string line = "finish " + label(world, entity) + " action " + std::to_string(action.id);
    note(world, action.type == Action::Type::move ? line + " move at " + text(position) : line + " " + type_names[static_cast<int>(action.type)]);
    if (action.home) world.leaving.push_back(entity);
    // The mission heard of a use of a path when it started.
    if (action.type != Action::Type::use_path) tell(world, entity, action, ended);
    // A treatment that brought its patient to full life is told as ended besides, as on the original.
    if (action.type == Action::Type::heal && action.flag && alive(world, action.object) && world.registry.get<Traits>(action.object).stabilised) {
        tell(world, entity, action, ActionEvent::What::finished);
    }
    // Completing an arrest removes the person's actions, which can move this queue in the
    // registry's storage, so the finished action leaves the queue first.
    const Action finished = std::move(action);
    actions->queue.pop_front();
    if (actions->queue.empty()) world.registry.erase<Actions>(entity);
    if (finished.type == Action::Type::arrest) complete_arrest(world, entity, finished);
    if (finished.type == Action::Type::use) complete_use(world, entity, finished);
    if (finished.type == Action::Type::throw_tool) set_tool(world, entity, Tool::none, "thrown by action " + std::to_string(finished.id));
    if (finished.type == Action::Type::enter_house || finished.type == Action::Type::leave_house) {
        const bool in = finished.type == Action::Type::enter_house && alive(world, finished.object);
        touch(world, entity);
        changed(world);
        world.registry.get<Traits>(entity).house = in ? static_cast<std::int32_t>(world.registry.get<Identity>(finished.object).map_id) : -1;
        note(world, label(world, entity) + (in ? " is in " : " is out of ") + finished.object_label);
    }
    if (finished.type == Action::Type::turn) turn(world, entity, finished);
    return true;
}

// The person an officer leads, or the object a person pulls, follows as on a rope: once farther
// than length it comes nearer until it is that far, facing the way it goes.
void trail(World& world, Entity holder, Entity follower, double length) {
    const Vec3 to = world.registry.get<Position>(holder).value;
    Vec3& at = world.registry.get<Position>(follower).value;
    const double dx = static_cast<double>(at[0]) - to[0], dy = static_cast<double>(at[1]) - to[1];
    const double dx2 = dx * dx, dy2 = dy * dy;
    const double apart = std::sqrt(dx2 + dy2);
    if (apart <= length) return;
    const Vec3 from = at;
    const double x = dx / apart * length, y = dy / apart * length;
    at = {static_cast<float>(to[0] + x), static_cast<float>(to[1] + y), to[2]};
    if (world.registry.get<Identity>(follower).kind == Kind::person) turn_along(world, follower, from, false);
    if (world.collision) carry(world, follower);
}
}

void clear_actions(World& world, Entity entity) {
    const auto* actions = world.registry.try_get<Actions>(entity);
    if (!actions) return;
    touch(world, entity);
    changed(world);
    for (const Action& action : actions->queue) note(world, removal(world, entity, action));
    world.registry.erase<Actions>(entity);
}

void skip_action(World& world, Entity entity, std::uint64_t id) {
    auto* actions = world.registry.try_get<Actions>(entity);
    if (!actions) return;
    const auto found = std::ranges::find(actions->queue, id, &Action::id);
    if (found == actions->queue.end()) return;
    touch(world, entity);
    changed(world);
    note(world, "skip " + label(world, entity) + " action " + std::to_string(id) + " " + type_names[static_cast<int>(found->type)] + ": the mission skips it");
    actions->queue.erase(found);
    if (actions->queue.empty()) world.registry.erase<Actions>(entity);
}

namespace {
struct Stop {
    Entity person{};
    std::size_t point = 0;
    std::int64_t stay_ms = 0;
};

// The stop a person on a path makes where it now is, if any; the point is taken from then on.
std::optional<Stop> stop_at(World& world, Entity person, PathFollow& following) {
    const std::int32_t role = world.registry.get<Traits>(person).role;
    constexpr std::int32_t gangster = 3, animal = 5;
    if (role == animal) return std::nullopt;
    const Vec3 at = world.registry.get<Position>(person).value;
    const auto within = [&](const WaitingPoint& point) {
        const double size = point.size;
        const double size2 = size * size;
        return distance2_xy(at, point.at) <= size2;
    };
    if (following.within >= 0 && within(world.level.waiting_points[static_cast<std::size_t>(following.within)])) return std::nullopt;
    following.within = -1;
    for (std::size_t i = 0; i < world.level.waiting_points.size(); ++i) {
        WaitingPoint& point = world.level.waiting_points[i];
        if (!point.active || point.type != (role == gangster ? 5u : 0u) || !within(point)) continue;
        following.within = static_cast<std::int32_t>(i);
        if (world.now_ms < point.taken_until_ms) continue;
        if (draw(world.level.path_rand_state) >= static_cast<double>(point.probability) * 0x8000) continue;
        const std::int64_t stay_ms = std::llround(static_cast<double>(point.duration_s) * 1000) + draw_below(world, std::llround(static_cast<double>(point.variance_s) * 1000));
        point.taken_until_ms = world.now_ms + stay_ms;
        return Stop{person, i, stay_ms};
    }
    return std::nullopt;
}

void stay(World& world, const Stop& stop) {
    const WaitingPoint& point = world.level.waiting_points[stop.point];
    note(world, "stop " + label(world, stop.person) + " at waiting point '" + point.name + "'");
    Vec3 faced = point.at;
    for (std::size_t i = 0; i < 3; ++i) {
        const double ahead = static_cast<double>(point.way[i]) * 1000;
        faced[i] = static_cast<float>(faced[i] + ahead);
    }
    push(world, stop.person, Insert::append, Action{.type = Action::Type::turn, .target = faced, .to_point = true});
    push(world, stop.person, Insert::append, Action{.type = Action::Type::wait, .remaining_ms = stop.stay_ms});
}
}

void advance(World& world) {
    // The end of a path and the start of an action can delete an object, so the passes run over a
    // copy of the list.
    const std::vector<Entity> pass = world.spawned;
    std::vector<Entity> ended;
    std::vector<Stop> stops;
    for (const Entity entity : pass) {
        if (!alive(world, entity)) continue;
        if (auto* traits = world.registry.try_get<Traits>(entity); traits && traits->injured && !traits->dead && traits->drain > 0) drain(world, entity, *traits);
        const Vec3 from = world.registry.get<Position>(entity).value;
        bool tried = false;
        const auto* actions = world.registry.try_get<Actions>(entity);
        if (auto* traits = actions ? world.registry.try_get<Traits>(entity) : nullptr) traits->busy_ms = world.now_ms;
        const bool backing = actions && actions->queue.front().route && actions->queue.front().route->backing && actions->queue.front().next == 0;
        if (progress(world, entity, tried)) ended.push_back(entity);
        if (!alive(world, entity)) continue;
        const Vec3 at = world.registry.get<Position>(entity).value;
        if (at != from) {
            turn_along(world, entity, from, backing);
            world.registry.remove<Animated>(entity);
            if (!world.level.waiting_points.empty() && !actions && world.registry.all_of<PathFollow, Traits>(entity)) {
                if (const std::optional<Stop> stop = stop_at(world, entity, world.registry.get<PathFollow>(entity))) stops.push_back(*stop);
            }
            // Occupants stand where their vehicle stands, from the same tick.
            if (const Cabin* cabin = world.registry.try_get<Cabin>(entity)) {
                for (const std::vector<Entity>* seated : {&cabin->passengers, &cabin->transports, &cabin->squad}) {
                    for (const Entity occupant : *seated) world.registry.get<Position>(occupant).value = at;
                }
            }
            // So does the person it carries, its body with it. One it leads and the object it pulls
            // trail behind it.
            if (const Holding* holding = world.registry.try_get<Holding>(entity)) {
                if (holding->arrested) {
                    trail(world, entity, holding->person, lead_distance);
                } else {
                    world.registry.get<Position>(holding->person).value = at;
                    if (world.collision) carry(world, holding->person);
                }
            }
            if (const Pulling* pulling = world.registry.try_get<Pulling>(entity)) trail(world, entity, pulling->object, pulling->length);
            // A train draws its waggons.
            if (world.registry.all_of<Train>(entity)) haul(world, entity);
        }
        if (!world.collision) continue;
        // One that has asked for another way waits on.
        if (!tried && !asking(world, entity)) world.registry.remove<Waiting>(entity);
        // A mover's body follows it before the next entity takes its step.
        if (at != from) carry(world, entity);
    }
    for (const Entity entity : pass) {
        if (alive(world, entity) && !std::ranges::contains(ended, entity)) start_action(world, entity);
    }
    for (const Stop& stop : stops) {
        if (alive(world, stop.person)) stay(world, stop);
    }
}

bool inside(const Trigger& trigger, Vec3 point) { return inside(trigger.outline, point); }

bool enters_triggers(Kind kind) { return kind == Kind::person || kind == Kind::vehicle; }

bool reports(const World& world, const Trigger& trigger, Entity entity) {
    const std::uint32_t kinds = trigger.kinds;
    if (kinds == 0) return true;
    const Identity& identity = world.registry.get<Identity>(entity);
    if ((kinds & trigger_by_name) && lower(identity.name) != lower(trigger.target)) return false;
    if (identity.kind == Kind::vehicle) {
        if (kinds & trigger_vehicles) return true;
        const Cabin* cabin = world.registry.try_get<Cabin>(entity);
        const std::int32_t type = cabin ? cabin->type : 0;
        return (kinds & trigger_vehicle_squads) && type != 0 && type != 25 && type != 26 && type != 27;
    }
    if (identity.kind == Kind::person) {
        if (kinds & trigger_persons) return true;
        const Traits* traits = world.registry.try_get<Traits>(entity);
        return (kinds & trigger_person_squads) && traits && traits->role == 2;
    }
    return false;
}

std::size_t set_trigger_active(World& world, std::string_view name, bool active) {
    std::size_t count = 0;
    for (Trigger& trigger : world.triggers) {
        if (lower(trigger.name) != lower(name)) continue;
        changed(world);
        if (world.journal && !world.journal->triggers_active) {
            std::vector<bool> saved;
            for (const Trigger& kept : world.triggers) saved.push_back(kept.active);
            world.journal->triggers_active = std::move(saved);
        }
        trigger.active = active;
        ++count;
    }
    note(world, std::string(active ? "activate" : "deactivate") + " trigger '" + std::string(name) + "': " + std::to_string(count) + " of that name");
    return count;
}

void answer_contact(World& world, Entity mover, Entity other, ContactAnswer answer) {
    if (answer == ContactAnswer::halt_continue || !alive(world, mover)) return;
    if (answer == ContactAnswer::ignore_continue) {
        Waiting& waiting = world.registry.get_or_emplace<Waiting>(mover);
        waiting.behind.reset();
        if (!std::ranges::contains(waiting.through, other)) waiting.through.push_back(other);
        note(world, "pass " + label(world, mover) + " through " + label(world, other) + ": the mission lets it");
        return;
    }
    world.registry.remove<Waiting>(mover);
    note(world, "path stop " + label(world, mover) + ": the mission ends its way");
    world.registry.remove<PathFollow>(mover);
}

void go_round(World& world, Entity person) {
    auto* following = world.registry.try_get<PathFollow>(person);
    if (!following || world.registry.get<Identity>(person).kind != Kind::person || world.registry.any_of<Actions, Inside, Held>(person)) return;
    const Vec3 at = world.registry.get<Position>(person).value;
    following->tries = at == following->tried ? following->tries + 1 : 1;
    following->tried = at;
    if (following->tries > 2) {
        following->tries = 0;
        push(world, person, Insert::append, Action{.type = Action::Type::wait, .remaining_ms = 3000});
        return;
    }
    const PathLine& line = world.navigation->paths[following->path];
    const Vec3 target = line.lane[following->reverse][following->next];
    push(world, person, Insert::append, Action{.type = Action::Type::move, .target = target, .path_speed = following->speed > 0 ? following->speed : static_cast<float>(line.speed)});
}

bool in_trigger(const World& world, const Trigger& trigger, Entity entity) {
    const Vec3 position = world.registry.get<Position>(entity).value;
    if (position[2] < trigger.bottom || position[2] > trigger.top) return false;
    const Body* body = world.registry.try_get<Body>(entity);
    if (!world.trigger_shapes || !world.collision || !body) return inside(trigger, position);
    if (inside(trigger, position)) return true;
    const std::size_t corners = trigger.outline.size();
    const auto corner = [&](std::size_t i) { return Point{trigger.outline[i % corners][0], trigger.outline[i % corners][1]}; };
    const BodyShape& shape = world.collision->shape_of(body->shape);
    const Point centre{position[0], position[1]};
    if (shape.boxes.empty()) {
        const double radius = world.registry.get<Identity>(entity).kind == Kind::person ? trigger_person_radius : shape.radius;
        const double radius2 = radius * radius;
        for (std::size_t i = 0; i < corners; ++i) {
            if (distance2(centre, corner(i), corner(i + 1)) < radius2) return true;
        }
        return false;
    }
    const Faces* faces = world.registry.try_get<Faces>(entity);
    const auto placed = world.placed_facings.find(world.registry.get<Identity>(entity).map_id);
    const Facing facing = faces ? faces->value : placed != world.placed_facings.end() ? placed->second : Facing{1, 0};
    for (const content::RouterBox& box : shape.boxes) {
        const std::vector<Point> footprint = hull(corners_of(box, position, facing));
        for (const Point& point : footprint) {
            if (inside(trigger, Vec3{static_cast<float>(point[0]), static_cast<float>(point[1]), 0})) return true;
        }
        for (std::size_t i = 0; i < corners; ++i) {
            if (in_hull(footprint, corner(i))) return true;
            for (std::size_t j = 0; j < footprint.size(); ++j) {
                if (crossing(corner(i), corner(i + 1), footprint[j], footprint[(j + 1) % footprint.size()])) return true;
            }
        }
    }
    return false;
}

void set_trigger_shapes(World& world, bool shapes) {
    world.trigger_shapes = shapes;
    for (Trigger& trigger : world.triggers) {
        trigger.inside.clear();
        for (const Entity entity : world.spawned) {
            if (alive(world, entity) && enters_triggers(world.registry.get<Identity>(entity).kind) && !world.registry.all_of<Inside>(entity) && reports(world, trigger, entity) &&
                in_trigger(world, trigger, entity)) {
                trigger.inside.push_back(entity);
            }
        }
    }
}

void check_triggers(World& world, const std::function<void(const std::string& trigger, Entity entity)>& report) {
    // Callbacks can delete and spawn, so the pass runs over a copy of the list.
    const std::vector<Entity> pass = world.spawned;
    for (std::size_t t = 0; t < world.triggers.size(); ++t) {
        for (const Entity entity : pass) {
            if (!alive(world, entity) || !enters_triggers(world.registry.get<Identity>(entity).kind)) continue;
            Trigger& trigger = world.triggers[t];
            const bool was = std::ranges::find(trigger.inside, entity) != trigger.inside.end();
            const bool is = !world.registry.all_of<Inside>(entity) && reports(world, trigger, entity) && in_trigger(world, trigger, entity);
            if (!is) {
                if (was) {
                    std::erase(trigger.inside, entity);
                    note(world, "trigger '" + trigger.name + "': " + label(world, entity) + " left");
                }
                continue;
            }
            if (!was) {
                insert_in_order(world.registry, trigger.inside, entity);
                note(world, "trigger '" + trigger.name + "': " + label(world, entity) + (trigger.active ? " entered" : " entered while it is switched off"));
            }
            if (trigger.active) report(std::string(trigger.name), entity);
        }
    }
}

void start_timer(World& world, std::string_view name, float delay, bool repeat) {
    changed(world);
    const auto period = static_cast<std::int64_t>(std::llround(static_cast<double>(delay) * 1000));
    std::string line = "timer start '" + std::string(name) + "' " + (repeat ? "interval " : "single ") + seconds(period) + " s due " + seconds(world.now_ms + period);
    // One timer per name, as StopTimer takes only a name (probe 8).
    if (const auto found = std::ranges::find(world.timers, name, &Timer::name); found != world.timers.end()) {
        line += ", replacing the one due " + seconds(found->due_ms);
        world.timers.erase(found);
    }
    world.timers.push_back({std::string(name), world.now_ms + period, period, repeat, world.next_timer++});
    note(world, line);
}

void stop_timer(World& world, std::string_view name) {
    changed(world);
    const auto found = std::ranges::find(world.timers, name, &Timer::name);
    if (found == world.timers.end()) {
        note(world, "timer stop '" + std::string(name) + "': none running");
        return;
    }
    world.timers.erase(found);
    note(world, "timer stop '" + std::string(name) + "'");
}

std::optional<Timer> fire_timer(World& world, std::uint64_t started_before) {
    auto due = world.timers.end();
    for (auto timer = world.timers.begin(); timer != world.timers.end(); ++timer) {
        if (timer->held_ms >= 0 || timer->due_ms > world.now_ms || timer->order >= started_before) continue;
        if (due == world.timers.end() || timer->due_ms < due->due_ms || (timer->due_ms == due->due_ms && timer->name < due->name)) due = timer;
    }
    if (due == world.timers.end()) return std::nullopt;
    Timer fired = *due;
    if (due->repeat) due->due_ms += due->period_ms;
    else world.timers.erase(due);
    note(world, "timer fire '" + fired.name + "'");
    return fired;
}

void set_terrain(World& world, std::uint32_t area, std::int32_t terrain) {
    changed(world);
    if (world.journal && !world.journal->terrains) world.journal->terrains = world.terrains;
    const auto name = [&](std::int32_t rule) { return rule < 0 ? std::string("none") : "'" + world.navigation->rules[static_cast<std::size_t>(rule)].name + "'"; };
    note(world, "terrain area " + std::to_string(area) + " '" + world.navigation->areas[area].name + "': " + name((*world.terrains)[area]) + " to " + name(terrain));
    auto terrains = std::make_shared<std::vector<std::int32_t>>(*world.terrains);
    (*terrains)[area] = terrain;
    world.terrains = std::move(terrains);
    ++world.topology;
}

void set_mover(World& world, Entity entity, content::MoverClass mover) {
    touch(world, entity);
    changed(world);
    note(world, "class " + label(world, entity) + ": " + std::to_string(static_cast<int>(mover)));
    world.registry.get<Identity>(entity).mover = mover;
    ++world.topology;
}

void hold_timers(World& world) {
    changed(world);
    for (Timer& timer : world.timers) {
        if (timer.held_ms < 0) timer.held_ms = timer.due_ms - world.now_ms;
    }
}

void release_timers(World& world) {
    changed(world);
    for (Timer& timer : world.timers) {
        if (timer.held_ms >= 0) timer.due_ms = world.now_ms + std::exchange(timer.held_ms, -1);
    }
}

std::int64_t effect_end(const content::Effect& effect, std::int64_t started_ms) {
    std::int64_t end = started_ms;
    for (const content::EffectLayer& layer : effect.layers) {
        const double longest = static_cast<double>(layer.lifetime) + std::abs(layer.lifetime_variation);
        if (layer.birth_rate <= 0 || layer.max_particles == 0 || longest <= 0) continue;
        if (!layer.burst) return std::numeric_limits<std::int64_t>::max();
        const double delay_ms = static_cast<double>(layer.delay) * 1000;
        const double first_ms = static_cast<double>(started_ms) + delay_ms;
        const double spread = static_cast<double>(layer.max_particles - 1) / layer.birth_rate;
        const double last_ms = first_ms + spread * 1000;
        const double ends_ms = last_ms + longest * 1000;
        end = std::max(end, static_cast<std::int64_t>(std::ceil(ends_ms)));
    }
    return end;
}

void set_door(World& world, Entity house, std::int32_t door, bool open) {
    if (door_open(world, house, door) == open) return;
    touch(world, house);
    changed(world);
    std::vector<std::int32_t>& doors = world.registry.get_or_emplace<OpenDoors>(house).open;
    if (open) doors.push_back(door);
    else std::erase(doors, door);
    if (doors.empty() && !world.registry.get<OpenDoors>(house).ceiling) world.registry.remove<OpenDoors>(house);
    note(world, "door " + std::to_string(door) + " of " + label(world, house) + (open ? " opens" : " closes"));
}

bool door_open(const World& world, Entity house, std::int32_t door) {
    const OpenDoors* doors = world.registry.try_get<OpenDoors>(house);
    return doors && std::ranges::contains(doors->open, door);
}

void show_ceiling(World& world, Entity house, bool shown) {
    const OpenDoors* now = world.registry.try_get<OpenDoors>(house);
    if (shown == !(now && now->ceiling)) return;
    touch(world, house);
    changed(world);
    OpenDoors& doors = world.registry.get_or_emplace<OpenDoors>(house);
    doors.ceiling = !shown;
    if (shown && doors.open.empty()) world.registry.remove<OpenDoors>(house);
    note(world, "ceiling of " + label(world, house) + (shown ? " on" : " off"));
}

bool ceiling_open(const World& world, Entity house) {
    if (const OpenDoors* doors = world.registry.try_get<OpenDoors>(house); doors && doors->ceiling) return true;
    constexpr std::int32_t squad_role = 2;
    const auto id = static_cast<std::int32_t>(world.registry.get<Identity>(house).map_id);
    for (const auto [entity, traits] : world.registry.view<Traits>().each()) {
        if (traits.house == id && traits.role == squad_role) return true;
    }
    return false;
}

PathFollow join_path(const Navigation& navigation, std::uint32_t path, bool vehicle, Vec3 position, std::optional<bool> reversed) {
    const PathLine& line = navigation.paths[path];
    const bool closed = line.mode == content::PathMode::loop;
    bool reverse = line.mode == content::PathMode::backward;
    if (line.mode == content::PathMode::ping_pong && vehicle) reverse = nearest_segment(line.lane[1], false, position).distance2 < nearest_segment(line.lane[0], false, position).distance2;
    if (reversed) reverse = *reversed;
    return {path, reverse, nearest_segment(line.lane[reverse], closed, position).end};
}

void begin(World& world) {
    // No host function begins a callback from inside another: a command a script issues there
    // runs as part of the callback issuing it, under its journal. So journals do not nest.
    if (world.journal) throw std::logic_error("a callback began while another's changes were being recorded");
    world.journal = Journal{.entities = {}, .timers = world.timers, .created = {}, .deleted = {}, .terrains = {}, .action_events = world.action_events.size(), .changes = 0};
}

void commit(World& world) {
    Journal journal = std::move(*world.journal);
    world.journal.reset();
    for (const Entity entity : journal.deleted) destroy(world, entity);
}

std::size_t rollback(World& world) {
    Journal journal = std::move(*world.journal);
    world.journal.reset();
    Registry& registry = world.registry;
    for (auto& [entity, saved] : journal.entities) {
        if (made_by(journal, entity)) continue;
        put_back(registry, entity, std::move(saved));
        // A body goes back with its object, as SetPosition or getting out moved it.
        if (world.collision && registry.all_of<Body>(entity)) carry(world, entity);
    }
    // A deleted entity kept its slot and components, so it comes back under its own identifier
    // and handles kept before the callback name it again.
    for (const Entity entity : journal.deleted) {
        if (made_by(journal, entity)) continue;
        registry.remove<Removed>(entity);
        index(world, entity);
        ++world.topology;
    }
    for (const Entity entity : journal.created) {
        if (!registry.all_of<Removed>(entity)) unindex(world, entity);
        destroy(world, entity);
        ++world.topology;
    }
    world.timers = std::move(journal.timers);
    if (journal.selection) world.selection = std::move(*journal.selection);
    if (journal.money) world.money = *journal.money;
    if (journal.terrains) {
        world.terrains = std::move(*journal.terrains);
        ++world.topology;
    }
    if (journal.loose_fires) world.loose_fires = std::move(*journal.loose_fires);
    if (journal.objects_selectable) world.objects_selectable = *journal.objects_selectable;
    if (journal.triggers_active) {
        for (std::size_t i = 0; i < world.triggers.size(); ++i) world.triggers[i].active = (*journal.triggers_active)[i];
    }
    if (journal.level) world.level = std::move(*journal.level);
    // What the callback set off is not heard of: actions it started, ended or removed are as before.
    world.action_events.resize(std::min(world.action_events.size(), journal.action_events));
    return journal.changes;
}
}
