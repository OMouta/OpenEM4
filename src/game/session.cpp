#include "game/session.hpp"
#include "content/e4p.hpp"
#include "content/files.hpp"
#include "content/router.hpp"
#include "content/terrain_rules.hpp"
#include "game/walk.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace game {
namespace {
using script::Handle;
using script::HostCall;
using script::HostError;
using script::TypeId;
using script::Value;

// Engine constants. The values are this host's own: the scripts use these names only as named
// constants, never as numbers (inventory section 4 and Appendix B), so any distinct values
// serve. Constants that scripts combine with | get one bit each.
void flags(script::Host& host, std::initializer_list<std::string_view> names) {
    std::int32_t bit = 1;
    for (const std::string_view name : names) {
        host.add_constant(name, bit);
        bit <<= 1;
    }
}

void enumeration(script::Host& host, std::initializer_list<std::string_view> names, std::int32_t first) {
    for (const std::string_view name : names) host.add_constant(name, first++);
}

// In the order of Kind.
constexpr std::string_view actor_names[]{"ACTOR_FLOOR", "ACTOR_OBJECT", "ACTOR_HOUSE", "ACTOR_OPEN_HOUSE", "ACTOR_VEHICLE", "ACTOR_PERSON", "ACTOR_PATH", "ACTOR_SPAWNPOINT", "ACTOR_VIRTUAL"};
std::int32_t actor_flag(Kind kind) { return std::int32_t{1} << static_cast<int>(kind); }

enum MoveMode : std::int32_t { MOVE_ABORT, MOVE_HOUSE_TO_HOUSE, MOVE_HOUSE_TO_POSITION, MOVE_INTO_HOUSE, MOVE_TO_POSITION };

// Callbacks the engine evidently calls on a mission by name (inventory section 3). The world
// calls the constructor, Start, OnTimer and OnTrigger; a trace lists the others a mission defines.
constexpr std::string_view mission_callbacks[]{
    "GetMissionState", "GetFailReason", "GetFailComment", "GetSuccessComment", "SerializeTo", "SerializeFrom", "OnPreAction", "OnPostAction",
    "OnAbortAction", "OnPathFinished", "OnCameraTransitionFinished", "OnSquadVehicleArrived", "OnSquadArrived", "OnMissionLeft",
    "Update", "OnStartBurning", "OnStopBurning", "OnExplode", "OnPostCommand", "OnCheckCommand", "OnPreCommand", "OnPhysicsEvent",
    "OnCheckMoveCollision", "GetRating", "OnHit", "OnCollision", "OnPersonInjured", "OnPersonKilled", "OnHalt", "OnRedirectVehicle",
    "OnActionTag", "OnCountDownEnded", "OnJumpToEntryPoint", "OnLoadSavegame", "OnUnitSelected", "OnVehicleBrowserOpened",
    "OnVehicleBrowserClicked", "OnHeliHasReachedFollowTarget", "OnDummyRifleShoot", "OnCheckSendToTarget", "OnObjectFullburned",
    "OnClickedElement", "OnKey0", "OnKey8",
};

Kind kind_of(std::uint32_t map_type) {
    switch (map_type) {
    case 4: return Kind::house;
    case 8: return Kind::vehicle;
    case 16: return Kind::person;
    case 8192: return Kind::open_house;
    default: return Kind::object;
    }
}

void collect_commands(const content::E4pElement& element, std::string_view parent, std::vector<std::string>& names) {
    if (element.name == "command" && parent == "commands") {
        if (const auto* name = element.attribute("name"); name && std::holds_alternative<std::string>(*name)) names.push_back(std::get<std::string>(*name));
    }
    for (const content::E4pElement& child : element.children) collect_commands(child, element.name, names);
}

std::string root_label(const std::filesystem::path& root) {
    const std::filesystem::path name = root.filename().empty() ? root.parent_path().filename() : root.filename();
    return name.generic_string();
}

std::string number(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", value);
    return text;
}

// A float or double as its bits in hexadecimal, so that a capture holds the exact value.
std::string bits(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(std::bit_cast<std::uint32_t>(value)));
    return text;
}
std::string bits(double value) {
    char text[24];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(value)));
    return text;
}
std::string bits(Vec3 point) { return bits(point[0]) + " " + bits(point[1]) + " " + bits(point[2]); }

// The most real time one frame catches up: 5 ticks at speed 1. Real time beyond it is dropped,
// so after a stall simulated time falls behind real time, and no tick is skipped or lengthened.
// The original's behaviour after a stall is not measured (T03); the bound is chosen.
constexpr std::chrono::nanoseconds catch_up = std::chrono::milliseconds(250);

// What scripts may set off at one tick boundary: commands issued, which run at that boundary and
// may issue more, and objects created. Without them a command that issues itself would hold the
// boundary forever. Chosen without evidence; work undone with a failed callback does not count.
constexpr std::size_t commands_per_tick = 1024;
constexpr std::size_t objects_per_tick = 1024;

// Thrown once a script has returned after an unload was asked for while it ran, to leave
// whatever the session was running; caught where that began (Session::State::guarded).
struct Unloading {};
}

struct Session::State {
    jobs::Scheduler serial{0};  // For route jobs when the session is given no scheduler.
    std::vector<std::filesystem::path> roots;
    World world;
    Entity floor{};  // What a click on the ground targets.
    Heights heights;

    script::Host host;
    std::unique_ptr<script::Runtime> runtime;
    std::vector<Load> loads;
    std::size_t loading = 0;  // The load whose constructors are running.
    std::vector<Command> commands;               // Every CommandScript part made, constructed or not.
    std::map<std::string, std::size_t> by_name;  // Lower-case name to the command that answers to it.
    std::vector<std::string> missions;           // Every MissionScript part made.
    std::optional<std::size_t> mission;          // The load holding the running mission.
    std::string mission_object;
    std::optional<Vec3> click;  // The floor point of the command being issued.
    std::map<std::string, std::size_t> executed;
    bool failed = false;
    // What a prototype file gives the objects made from it, read once.
    struct Prototype {
        std::vector<std::string> commands;
        std::optional<content::MoverClass> mover;
        std::vector<content::RouterBox> boxes, physics;
        // Why it gives no commands, no class, no router boxes, or no physics boxes.
        std::string error, class_error, box_error, physics_error;
        bool told_commands = false, told_class = false, told_boxes = false, told_physics = false;
        std::optional<std::uint32_t> shape;  // Its body's shape in the world's collision world.
    };
    std::map<std::string, Prototype> prototypes;  // By logical path.
    // The names Game::GetActors was asked for, lower case. An ActorList's handle is an index here.
    std::vector<std::string> actor_lists;

    // A command issued and not yet run: a click on the floor or an object, or a command a script
    // issued with Game::ExecuteCommand or an execute action.
    struct Order {
        std::int64_t due_ms = 0;  // The tick boundary it runs at.
        std::uint64_t number = 0;  // In the order issued.
        std::string command;
        Entity caller{};
        std::string caller_label;  // For the trace, should the caller or target be deleted first.
        Entity target{};
        std::string target_label;
        std::optional<Vec3> point;  // Where the floor was clicked.
        std::int32_t child = 0;
        bool scripted = false;
    };
    std::vector<Order> pending;  // By due time, then in the order issued.
    std::uint64_t next_order = 0;
    // What scripts have set off at the boundary counted_ms, toward commands_per_tick and
    // objects_per_tick.
    std::int64_t counted_ms = -1;
    std::size_t issued = 0, created = 0;
    bool paused = false;
    int speed = 1;  // Ticks per tick of real time.
    std::chrono::nanoseconds owed{};  // Simulated time due that no tick has run yet.
    // Above 0 while the session runs something that can run scripts. An unload asked for then
    // waits for the script running to return.
    int running = 0;
    bool unload_asked = false;
    std::function<void(std::string_view, const HostCall&)> on_call;

    TypeId actor = 0, game_object = 0, person = 0, vehicle = 0, command_script = 0, mission_script = 0, vector = 0, move_result = 0;
    // A virtual object, whose handle indexes the navigation's areas, and a list of actors.
    TypeId virtual_object = 0, actor_list = 0;

    void register_host();
    void load_world(std::vector<std::filesystem::path> search, const content::E4mMap& map, std::string_view map_name);
    void unload_world();
    void queue(Order order);
    void run(const Order& order);
    void run_commands();
    void tick();
    // For capture: what a handle names, and a script value.
    std::string target(const Handle& handle) const;
    void write(std::string& out, const Value& value) const;

    void add(const std::string& signature, std::function<Value(HostCall&)> function) {
        host.add(signature, [this, signature, function = std::move(function)](HostCall& call) {
            ++executed[signature];
            if (on_call) on_call(signature, call);
            return function(call);
        });
    }

    // Leaves what the session is running if an unload was asked for. Called only where no
    // script is running.
    void checkpoint() const {
        if (unload_asked) throw Unloading{};
    }

    // Runs work that can run scripts. An unload asked for meanwhile happens once the script
    // running has returned, and the work stops there: nothing after that callback runs.
    template <typename Work>
    void guarded(Work&& work) {
        ++running;
        try {
            work();
        } catch (const Unloading&) {
        } catch (...) {
            --running;
            throw;
        }
        --running;
        if (running == 0 && unload_asked) unload_world();
    }

    TypeId type_of(Kind kind) const {
        switch (kind) {
        case Kind::floor: return actor;
        case Kind::person: return person;
        case Kind::vehicle: return vehicle;
        default: return game_object;
        }
    }
    // Command and mission parts are numbered per world; their handles carry the world's
    // generation, so that one kept from an unloaded world matches nothing.
    std::uint32_t part_generation() const { return static_cast<std::uint32_t>(world.generation); }
    Kind kind(Entity entity) const { return world.registry.get<Identity>(entity).kind; }
    // The handle is the identifier, as its slot and its version.
    script::Object handle_of(Entity entity) const {
        const TypeId type = type_of(kind(entity));
        return {type, Handle{type, static_cast<std::uint32_t>(entt::to_entity(entity)), entt::to_version(entity)}};
    }
    static Entity entity_of(const Handle& handle) { return entt::entt_traits<Entity>::construct(handle.index, handle.generation); }
    // The world object a handle names. The runtime has checked that a non-null one is alive.
    Entity object_at(const Handle& handle, std::string_view what) const {
        if (handle.type == 0) throw HostError(std::string(what) + " is null");
        if (handle.type == command_script || handle.type == mission_script) throw HostError(std::string(what) + " is a script object, not a world object");
        if (handle.type == virtual_object || handle.type == actor_list) throw HostError(std::string(what) + " is not an object on the map");
        return entity_of(handle);
    }
    // The areas an ActorList holds: the virtual objects of its name, in the map's order.
    std::vector<std::uint32_t> listed(const HostCall& call) const {
        const std::string& name = actor_lists.at(std::get<script::Object>(call.self).handle.index);
        std::vector<std::uint32_t> areas;
        for (std::uint32_t i = 0; world.navigation && i < world.navigation->areas.size(); ++i) {
            if (lower(world.navigation->areas[i].name) == name) areas.push_back(i);
        }
        return areas;
    }
    Entity self(const HostCall& call) const { return object_at(std::get<script::Object>(call.self).handle, "the object"); }
    Command& command(const HostCall& call) { return commands.at(std::get<script::Object>(call.self).handle.index); }

    Value make_vector(const HostCall& call, Vec3 point) const {
        Value made = call.record(vector);
        auto& fields = std::get<script::Record>(made).store->slots;
        for (std::size_t i = 0; i < 3; ++i) fields[i] = point[i];
        return made;
    }
    static Vec3 point_of(const Value& value) {
        const auto& fields = std::get<script::Record>(value).store->slots;
        return {std::get<float>(fields[0]), std::get<float>(fields[1]), std::get<float>(fields[2])};
    }
    static Insert insertion(std::int32_t mode) {
        if (mode < 0 || mode > static_cast<std::int32_t>(Insert::replace_first)) throw HostError("insertion mode " + std::to_string(mode) + " is not an ACTION_* constant");
        return static_cast<Insert>(mode);
    }

    float ground(float x, float y) const { return ground_height(heights, x, y); }

    void report(const script::RuntimeError& error) {
        const std::string text = error.what();
        for (std::size_t start = 0; start < text.size();) {
            const std::size_t end = std::min(text.find('\n', start), text.size());
            note(world, "error " + text.substr(start, end - start));
            start = end + 1;
        }
    }

    std::string describe(const Value& value) const {
        if (std::holds_alternative<std::monostate>(value)) return "";
        if (const auto* x = std::get_if<bool>(&value)) return *x ? " = true" : " = false";
        if (const auto* x = std::get_if<std::int32_t>(&value)) return " = " + std::to_string(*x);
        if (const auto* x = std::get_if<float>(&value)) return " = " + number(*x);
        if (const auto* x = std::get_if<double>(&value)) return " = " + number(*x);
        if (const auto* x = std::get_if<script::String>(&value)) return x->chars ? " = '" + x->chars->text + "'" : " = null";
        return " = (value)";
    }

    // Undoes what the callback that began at begin(world) changed, also the commands it issued.
    std::size_t undo(std::uint64_t first_order, std::tuple<std::int64_t, std::size_t, std::size_t> counts) {
        std::size_t undone = rollback(world);
        undone += std::erase_if(pending, [&](const Order& order) { return order.number >= first_order; });
        std::tie(counted_ms, issued, created) = counts;
        return undone;
    }

    // Runs one callback. A failure is traced and undone, and the run goes on.
    std::optional<Value> callback(std::size_t load, const std::string& object, const std::string& method, std::vector<Value> arguments, const std::string& shown) {
        const std::string name = object + "::" + method;
        note(world, "enter " + name + "(" + shown + ") [load " + std::to_string(load + 1) + "]");
        begin(world);
        const std::uint64_t first_order = next_order;
        const auto counts = std::tuple(counted_ms, issued, created);
        std::optional<Value> result;
        try {
            result = runtime->call(*loads[load].module, object, method, arguments);
            commit(world);
            note(world, "return " + name + describe(*result));
        } catch (const script::RuntimeError& error) {
            const std::size_t undone = undo(first_order, counts);
            report(error);
            note(world, "rollback " + std::to_string(undone) + " changes");
            failed = true;
        } catch (...) {
            undo(first_order, counts);
            throw;
        }
        checkpoint();
        settle(world);
        return result;
    }

    // Counts one more of what scripts set off at this boundary, or fails the call past the bound.
    void count(std::size_t& counter, std::size_t bound, const char* what) {
        if (counted_ms != world.now_ms) {
            counted_ms = world.now_ms;
            issued = created = 0;
        }
        if (counter == bound) throw HostError("more than " + std::to_string(bound) + " " + what + " by scripts at one tick boundary");
        ++counter;
    }

    // A command a script issues runs at this tick boundary, after the commands already waiting
    // for it, so after the callback issuing it has returned. Whether the original runs it at once,
    // inside the call, is not known (probe 16).
    // The target may have been deleted, as an execute action's can be while it waits, so its
    // label is given: the command is dropped when it runs.
    void issue_scripted(std::string_view command, Entity caller, Entity target, const std::string& target_label, std::int32_t child) {
        count(issued, commands_per_tick, "commands issued");
        note(world, "queue " + std::string(command) + " for " + label(world, caller) + " at " + target_label + " child " + std::to_string(child));
        queue({.due_ms = world.now_ms, .number = 0, .command = std::string(command), .caller = caller, .caller_label = label(world, caller), .target = target,
               .target_label = target_label, .point = {}, .child = child, .scripted = true});
    }

    Prototype& prototype_of(const std::string& logical) {
        auto [found, added] = prototypes.try_emplace(logical);
        if (added) {
            Prototype& read = found->second;
            try {
                const content::E4pFile file = content::read_e4p(content::read_file(content::find_logical(roots, logical)));
                collect_commands(file.root, "", read.commands);
                try {
                    read.mover = content::mover_class(file);
                } catch (const content::Error& error) {
                    read.class_error = error.what();
                }
                try {
                    read.boxes = content::router_boxes(file);
                } catch (const content::Error& error) {
                    read.box_error = error.what();
                }
                try {
                    read.physics = content::physics_boxes(file);
                } catch (const content::Error& error) {
                    read.physics_error = error.what();
                }
            } catch (const content::Error& error) {
                read.error = read.class_error = read.box_error = read.physics_error = error.what();
            }
        }
        return found->second;
    }

    // What an object made from a prototype holds: the prototype's E4P commands.
    const std::vector<std::string>& commands_of(const std::string& logical) {
        Prototype& read = prototype_of(logical);
        if (!read.error.empty() && !read.told_commands) note(world, "prototype " + logical + " gives no commands: " + read.error);
        read.told_commands = true;
        return read.commands;
    }

    // The class of mover a prototype's TerrainClass gives. A vehicle whose prototype gives none
    // is a car and a person a civilian (chosen without evidence).
    content::MoverClass class_of(const std::string& logical, Kind kind) {
        Prototype& read = prototype_of(logical);
        if (read.mover) return *read.mover;
        const content::MoverClass fallback = kind == Kind::vehicle ? content::MoverClass::car : content::MoverClass::civilian;
        if (!read.told_class) note(world, "prototype " + logical + " gives no terrain class: " + read.class_error + "; it moves as class " + std::to_string(static_cast<int>(fallback)));
        read.told_class = true;
        return fallback;
    }

    // The boxes a prototype's router collisions name, none if it cannot be read.
    const std::vector<content::RouterBox>& boxes_of(const std::string& logical) {
        Prototype& read = prototype_of(logical);
        if (!read.box_error.empty() && !read.told_boxes) note(world, "prototype " + logical + " gives no router boxes: " + read.box_error);
        read.told_boxes = true;
        return read.boxes;
    }

    // The shape of the body an object of a prototype gets, if any. A person is an upright cylinder
    // with the persons' walking radius and height: persons' physics is kept in another file or is
    // a ragdoll. A vehicle is its physics boxes, or without any a cylinder with the vehicles'
    // walking radius and height. Any other object is its physics boxes, or has no body (both
    // chosen without evidence, probe 27).
    std::optional<std::uint32_t> person_shape, vehicle_shape;
    std::optional<std::uint32_t> shape_for(const std::string& logical, Kind kind) {
        if (kind == Kind::person) {
            if (!person_shape) person_shape = world.collision->shape({{}, person_agent.radius, person_agent.height});
            return person_shape;
        }
        Prototype& read = prototype_of(logical);
        // A file that cannot be read is told of once already, as giving no commands or class.
        if (!read.physics_error.empty() && read.error.empty() && !read.told_physics) note(world, "prototype " + logical + " gives no physics boxes: " + read.physics_error);
        read.told_physics = true;
        if (!read.shape && !read.physics.empty()) read.shape = world.collision->shape({read.physics, 0, 0});
        if (read.shape || kind != Kind::vehicle) return read.shape;
        if (!vehicle_shape) vehicle_shape = world.collision->shape({{}, vehicle_agent.radius, vehicle_agent.height});
        return vehicle_shape;
    }

    // Bodies for the objects the map places, in its order: built on a map with navigation, where
    // movers go by routes and paths.
    void build_collision(const std::vector<std::pair<Entity, const content::E4mObject*>>& placed);

    // What routes and paths read, built when a map has streets, virtual objects or paths: the
    // network, the areas with the terrain rules of Specs/terrain.xml, each person's and vehicle's
    // class, the placed objects that follow paths, and the ground persons walk and vehicles drive
    // off the streets.
    void build_navigation(const content::E4mMap& map, const std::vector<std::pair<Entity, const content::E4mObject*>>& movers);

    Load& load(std::string_view logical) {
        const std::filesystem::path file = content::find_logical(roots, logical);
        const content::Lookup lookup = content::trace_logical(roots, logical);
        const auto selected = std::ranges::find(lookup.candidates, file, &content::Candidate::file);
        const auto root = static_cast<std::size_t>(std::ranges::find(roots, selected->root) - roots.begin());
        loading = loads.size();
        loads.push_back({std::string(logical), root, nullptr});
        note(world, "load " + std::to_string(loading + 1) + " " + std::string(logical) + " from root " + std::to_string(root));
        begin(world);
        try {
            loads.back().module = runtime->load(roots, logical, static_cast<std::int32_t>(loading + 1));
        } catch (...) {
            rollback(world);
            loads.pop_back();
            throw;
        }
        const std::vector<script::RuntimeError>& errors = loads.back().module->errors();
        for (const script::RuntimeError& error : errors) report(error);
        // A file that loads with errors keeps no change its constructors made to the world.
        if (errors.empty()) {
            commit(world);
        } else if (const std::size_t undone = rollback(world); undone > 0) {
            note(world, "rollback " + std::to_string(undone) + " changes");
        }
        return loads.back();
    }

    // Names the constructed commands of the newest load. The first command loaded under a name,
    // compared without case, answers to it (probes 2 and 3).
    void name_commands() {
        const std::size_t load = loads.size() - 1;
        for (const script::Module::Instance& instance : loads[load].module->instances()) {
            if (instance.error || instance.part.handle.type != command_script) continue;
            const auto [found, added] = by_name.try_emplace(lower(instance.name), instance.part.handle.index);
            if (!added) {
                note(world, "duplicate " + instance.name + " [load " + std::to_string(load + 1) + "]: " + commands[found->second].name + " [load " +
                                std::to_string(commands[found->second].load + 1) + "] keeps the name");
            }
        }
    }

    void fire(const Timer& timer) {
        if (!mission) {
            note(world, "timer '" + timer.name + "' has no mission to call");
            return;
        }
        if (!loads[*mission].module->defines(mission_object, "OnTimer")) {
            note(world, "timer '" + timer.name + "': the mission has no OnTimer");
            return;
        }
        // OnTimer's second argument is the timer's period. Only 3 of 35 installed missions read
        // it, and what the original passes is unknown (probe 8).
        const float period = static_cast<float>(timer.period_ms) / 1000;
        callback(*mission, mission_object, "OnTimer", {script::text(timer.name), period}, "'" + timer.name + "', " + number(period));
    }

    // OnTrigger(const char *trigger, Actor *collider), as 29 installed missions define it. Nothing
    // is called when an object leaves.
    void entered(const std::string& trigger, Entity entity) {
        if (!mission || !loads[*mission].module->defines(mission_object, "OnTrigger")) return;
        callback(*mission, mission_object, "OnTrigger", {script::text(trigger), handle_of(entity)}, "'" + trigger + "', " + label(world, entity));
    }
};

void Session::State::load_world(std::vector<std::filesystem::path> search, const content::E4mMap& map, std::string_view map_name) {
    unload_world();
    world.trace.clear();
    executed.clear();
    failed = false;
    clear(world);
    roots = std::move(search);
    heights = {map.height_columns, map.height_rows, map.heights};

    // An object's commands are the map's list, or its prototype's when the map's is empty. In the
    // 12 placed objects of the base maps that have a list, the list replaces the prototype's;
    // whether an empty one means none or the prototype's is not known.
    std::size_t counts[6]{};
    floor = spawn(world, Identity{.kind = Kind::floor}, {}, {});
    std::vector<std::pair<Entity, const content::E4mObject*>> placed_all, movers;
    for (const content::E4mObject& placed : map.objects) {
        std::vector<std::string> commands = placed.commands.empty() ? commands_of(placed.prototype) : placed.commands;
        const Kind kind = kind_of(placed.type);
        ++counts[static_cast<int>(kind)];
        const Entity entity = spawn(world, Identity{.kind = kind, .map_id = placed.id, .name = placed.name, .prototype = placed.prototype, .mover = {}}, placed.position, std::move(commands));
        placed_all.emplace_back(entity, &placed);
        if (kind == Kind::person || kind == Kind::vehicle) movers.emplace_back(entity, &placed);
        world.next_id = std::max(world.next_id, placed.id + 1);
    }
    note(world, "map " + std::string(map_name) + ": " + std::to_string(map.objects.size()) + " objects, " + std::to_string(counts[static_cast<int>(Kind::person)]) +
                    " persons, " + std::to_string(counts[static_cast<int>(Kind::vehicle)]) + " vehicles, " + std::to_string(counts[static_cast<int>(Kind::house)]) + " houses");
    for (std::size_t i = 0; i < roots.size(); ++i) note(world, "root " + std::to_string(i) + " " + root_label(roots[i]));
    note(world, "step " + number(static_cast<double>(world.step_ms) / 1000) + " s, persons move " + number(world.person_speed) + " units/s, vehicles " +
                    number(world.vehicle_speed));
    if (!map.streets.empty() || !map.virtual_objects.empty() || !map.paths.empty()) {
        build_navigation(map, movers);
        build_collision(placed_all);
    }
    // A person or vehicle the map places inside a trigger is inside from the start and is not
    // reported (chosen without evidence; probe 17).
    for (const content::E4mShape& shape : map.triggers) {
        Trigger trigger{shape.name, {}, {}};
        for (const auto& point : shape.points) trigger.outline.push_back({point[0], point[1]});
        for (const Entity entity : world.spawned) {
            if (enters_triggers(kind(entity)) && inside(trigger, world.registry.get<Position>(entity).value)) trigger.inside.push_back(entity);
        }
        note(world, "trigger '" + trigger.name + "': " + std::to_string(trigger.outline.size()) + " points, " + std::to_string(trigger.inside.size()) + " inside");
        world.triggers.push_back(std::move(trigger));
    }
    runtime = std::make_unique<script::Runtime>(host);
}

void Session::State::build_navigation(const content::E4mMap& map, const std::vector<std::pair<Entity, const content::E4mObject*>>& movers) {
    std::vector<content::TerrainRule> rules;
    std::string missing;
    try {
        rules = content::reading("mod:Specs/terrain.xml", [&] { return content::read_terrain_rules(content::read_file(content::find_logical(roots, "mod:Specs/terrain.xml"))); });
    } catch (const content::Error& error) {
        missing = error.what();
    }
    auto navigation = std::make_shared<Navigation>(game::build_navigation(map, std::move(rules)));
    const auto streets = [&](bool water) { return std::ranges::count_if(map.streets, [&](const content::E4mStreet& street) { return street.water == water && street.points.size() >= 2; }); };
    note(world, "navigation: " + std::to_string(navigation->areas.size()) + " areas, " + std::to_string(streets(false)) + " streets in " + std::to_string(navigation->land.lanes.size()) +
                    " lanes, " + std::to_string(streets(true)) + " waterways in " + std::to_string(navigation->water.lanes.size()) + " lanes, " + std::to_string(navigation->paths.size()) + " paths");
    if (!missing.empty() && !navigation->areas.empty()) note(world, "no terrain rules, so areas restrict nothing: " + missing);
    for (std::size_t i = 0; i < navigation->areas.size(); ++i) {
        if (navigation->terrains[i] < 0 && missing.empty()) note(world, "area " + std::to_string(i) + " '" + navigation->areas[i].name + "' names a terrain the rules lack");
    }

    // A vehicle placed on a path moves as traffic while it follows it. Nothing in the files gives
    // cars in traffic that class; BH's siren control sets it again on cars that rejoin their path
    // (chosen without evidence, probe 21). Paths are found by their exact name.
    std::map<std::string, std::uint32_t> paths;
    for (std::uint32_t i = 0; i < navigation->paths.size(); ++i) paths.try_emplace(navigation->paths[i].name, i);
    std::size_t persons = 0, vehicles = 0, lacking = 0;
    for (const auto& [entity, placed] : movers) {
        Identity& identity = world.registry.get<Identity>(entity);
        const bool vehicle = identity.kind == Kind::vehicle;
        identity.mover = class_of(placed->prototype, identity.kind);
        if (placed->path.empty()) continue;
        const auto path = paths.find(placed->path);
        if (path == paths.end()) {
            ++lacking;
            continue;
        }
        if (vehicle) identity.mover = content::MoverClass::traffic;
        world.registry.emplace<PathFollow>(entity, join_path(*navigation, path->second, vehicle, placed->position));
        ++(vehicle ? vehicles : persons);
    }
    if (persons + vehicles + lacking > 0) {
        note(world, "following paths: persons " + std::to_string(persons) + ", vehicles " + std::to_string(vehicles) + "; naming a path the map lacks " + std::to_string(lacking));
    }

    // The walkable ground, around the router boxes of the objects the map places. Persons and
    // vehicles move and are left out, and objects spawned or deleted later change nothing (both
    // chosen without evidence, probe 24).
    WalkInput input{&navigation->heights, {}, &navigation->areas, walk_extent(map)};
    std::size_t blocking = 0;
    for (const content::E4mObject& placed : map.objects) {
        const Kind kind = kind_of(placed.type);
        if (kind == Kind::person || kind == Kind::vehicle) continue;
        const std::vector<content::RouterBox>& boxes = boxes_of(placed.prototype);
        blocking += !boxes.empty();
        for (const content::RouterBox& box : boxes) input.obstacles.push_back(place_box(box, placed));
    }
    navigation->persons = std::make_shared<const WalkMesh>(build_walk_mesh(input, person_agent, *world.jobs));
    navigation->vehicles = std::make_shared<const WalkMesh>(build_walk_mesh(input, vehicle_agent, *world.jobs));
    const auto described = [](const WalkMesh& mesh) { return std::to_string(mesh.tiles) + " tiles, " + std::to_string(mesh.polygons) + " polygons"; };
    note(world, "walkable ground: " + std::to_string(input.obstacles.size()) + " router boxes of " + std::to_string(blocking) + " objects; persons " + described(*navigation->persons) +
                    "; vehicles " + described(*navigation->vehicles));
    world.terrains = std::make_shared<const std::vector<std::int32_t>>(navigation->terrains);
    world.navigation = std::move(navigation);
}

void Session::State::build_collision(const std::vector<std::pair<Entity, const content::E4mObject*>>& placed) {
    world.collision = std::make_unique<Collision>();
    std::size_t objects = 0, movers = 0;
    for (const auto& [entity, object] : placed) {
        const Kind of = kind(entity);
        const std::optional<std::uint32_t> shape = shape_for(object->prototype, of);
        if (!shape) continue;
        embody(world, entity, *shape, object->rotation);
        ++(of == Kind::person || of == Kind::vehicle ? movers : objects);
    }
    note(world, "collision: bodies for " + std::to_string(objects) + " objects and " + std::to_string(movers) + " persons and vehicles, " +
                    std::to_string(world.collision->shapes()) + " shapes");
}

void Session::State::unload_world() {
    unload_asked = false;
    if (!runtime) return;
    // Destructors run newest load first, as the reverse of construction. When the original runs
    // them is not known (probe 4). An unload asked for while they run is this one.
    ++running;
    for (std::size_t i = loads.size(); i-- > 0;) {
        note(world, "unload " + std::to_string(i + 1) + " " + loads[i].logical);
        const std::vector<script::RuntimeError> errors = runtime->unload(*loads[i].module);
        for (const script::RuntimeError& error : errors) report(error);
        failed = failed || !errors.empty();
    }
    --running;
    unload_asked = false;
    std::vector<Load>().swap(loads);
    runtime.reset();
    std::vector<Command>().swap(commands);
    by_name.clear();
    std::vector<std::string>().swap(missions);
    mission.reset();
    mission_object.clear();
    std::vector<std::filesystem::path>().swap(roots);
    heights = {};
    floor = {};
    std::vector<Order>().swap(pending);
    next_order = 0;
    counted_ms = -1;
    issued = created = 0;
    prototypes.clear();
    person_shape.reset();
    vehicle_shape.reset();
    std::vector<std::string>().swap(actor_lists);
    click.reset();
    paused = false;
    speed = 1;
    owed = {};
    clear(world);
}

void Session::State::register_host() {
    actor = host.add_class("Actor");
    game_object = host.add_class("GameObject", "Actor");
    person = host.add_class("Person", "GameObject");
    vehicle = host.add_class("Vehicle", "GameObject");
    // Types without functions, so that a script declaring them loads (mission 01's fields).
    host.add_class("Path");
    host.add_class("GameObjectList");
    // Scripts reach virtual objects as Actors from an ActorList. No script names VirtualObject.
    virtual_object = host.add_class("VirtualObject", "Actor");
    actor_list = host.add_class("ActorList");
    command_script = host.add_class("CommandScript");
    mission_script = host.add_class("MissionScript");
    vector = host.add_struct("struct Vector { float x; float y; float z; };");
    // What CheckMoveConditions returns, with the fields base MoveTo reads. The class of
    // EnterHouse and LeaveHouse is not known; scripts only take their address.
    move_result = host.add_struct(
        "struct MoveResult { int Mode; Vector Target; Vector Intermediate1; Vector Intermediate2; GameObject EnterHouse; GameObject LeaveHouse; bool UnInstall; "
        "bool BasketDown; };");

    host.add_constant("NULL", 0);
    enumeration(host, {"ACTION_NEWLIST", "ACTION_APPEND", "ACTION_INSERT", "ACTION_INSERTAFTERFIRST", "ACTION_REPLACEFIRST"}, 0);
    for (std::size_t i = 0; i < std::size(actor_names); ++i) host.add_constant(actor_names[i], std::int32_t{1} << i);
    enumeration(host, {"MOVE_ABORT", "MOVE_HOUSE_TO_HOUSE", "MOVE_HOUSE_TO_POSITION", "MOVE_INTO_HOUSE", "MOVE_TO_POSITION"}, 0);
    // The families command constructors pass to their set-up calls.
    flags(host, {"RESTRICT_BULLDOZABLE", "RESTRICT_BURNING", "RESTRICT_COOLABLE", "RESTRICT_CUTABLE", "RESTRICT_FLOTSAM", "RESTRICT_HASCHAINSAW",
                 "RESTRICT_HASFIREAXE", "RESTRICT_HASFIREEXT", "RESTRICT_HASFIREHOSE", "RESTRICT_HASFLASHGRENADE", "RESTRICT_HASJUMPPAD",
                 "RESTRICT_HASROADBLOCK", "RESTRICT_HASSHEARS", "RESTRICT_IDLE", "RESTRICT_NOTARRESTED", "RESTRICT_NOTBURNING", "RESTRICT_NOTDESTROYED",
                 "RESTRICT_NOTINJURED", "RESTRICT_NOTLINKED", "RESTRICT_PULLABLE", "RESTRICT_RECOVERABLE", "RESTRICT_SELFEXECUTE", "RESTRICT_SHOOTABLE",
                 "RESTRICT_TRANSPORTABLE", "RESTRICT_USABLE"});
    flags(host, {"RESTRICT2_CANBEPICKEDUP", "RESTRICT2_ISHYDRANT", "RESTRICT2_ISHYDRANTORSELF"});
    flags(host, {"CPE_ACCESSIBLE_HOUSE", "CPE_ASKABLE_PERSON", "CPE_CAR_W_ENCLOSED_PERSON", "CPE_COOLABLE_OBJECTS", "CPE_CUTABLE_OBJECTS",
                 "CPE_DROWNING_PERSONS", "CPE_EXTINGUISHABLE_OBJECTS", "CPE_FREE_DLK", "CPE_FREE_HOSE_CONNECTION", "CPE_HOUSE_FOR_JUMPPAD",
                 "CPE_INJURED_PERSON", "CPE_LOCKED_HOUSE", "CPE_NONIJURED_PERSON", "CPE_OBJECTS_PULLABLE", "CPE_REPAIRABLE_CAR",
                 "CPE_USABLE_WM_OBJECTS", "CPE_WOUNDED_SQUAD"});
    flags(host, {"OF_ACCESSIBLE", "OF_BLOCKED", "OF_CARRYABLE_BY_BULLDOZER", "OF_COOLABLE", "OF_CUTABLE", "OF_FLOTSAM", "OF_HAS_CHAINSAW",
                 "OF_HAS_FIREAXE", "OF_HAS_FIRE_EXTINGUISHER", "OF_HAS_FLASHGRENADE", "OF_HAS_HOSE", "OF_HAS_JUMPPAD", "OF_HAS_ROADBLOCK",
                 "OF_HAS_SHEARS", "OF_HIDDEN", "OF_PERSON_ENCLOSED", "OF_PULLABLE", "OF_RECOVERABLE", "OF_SHOOTABLE", "OF_TRANSPORTABLE", "OF_USABLE",
                 "OF_USABLE_WITH_MEGAPHONE"});
    host.add_constant("EQUIP_NONE", 0);
    flags(host, {"EQUIP_BOTTLE", "EQUIP_CHAINSAW", "EQUIP_DEALERCASE", "EQUIP_DUMMYRIFLE", "EQUIP_EMERGENCY_CASE", "EQUIP_FIREAXE", "EQUIP_FIREHOSE",
                 "EQUIP_FIRE_EXTINGUISHER", "EQUIP_FLASHGRENADE", "EQUIP_JUMPPAD", "EQUIP_PISTOL", "EQUIP_REDIRECTSIGN", "EQUIP_RIFLE", "EQUIP_ROADBLOCK",
                 "EQUIP_SHEARS", "EQUIP_STARTERFLAG", "EQUIP_THW_CASE", "EQUIP_TVCAMERA"});
    // Literal group IDs in the scripts run from 19 to 98, which suggests the engine's own groups
    // lie below 19.
    enumeration(host, {"CGROUP_ARREST", "CGROUP_CANNON_WAW", "CGROUP_CARRY_PERSON", "CGROUP_CRANE", "CGROUP_DLK_BASKET", "CGROUP_DOG",
                       "CGROUP_DRAW_WEAPON", "CGROUP_FIREHOSE", "CGROUP_GETEQUIPMENT", "CGROUP_INSTALL", "CGROUP_LIGHT", "CGROUP_PICKUP",
                       "CGROUP_PULLING", "CGROUP_SEARCHLIGHT", "CGROUP_SHIPDROP", "CGROUP_UNLOADVEHICLE"},
                1);
    enumeration(host, {"CFN_FAIL", "CFN_NEEDED"}, 1);
    // The classes SetTerrain gives, as their numbers in Specs/terrain.xml's order. Scripts never
    // use the numbers. TERRAIN_TRACKVEHICLE is taken for the track class, which Data gives trains
    // (chosen without evidence). TERRAIN_RAISE and TERRAIN_SOFTEN are the editor's brush modes.
    for (const auto& [name, mover] : {std::pair{"TERRAIN_ANYTHING", content::MoverClass::anything}, std::pair{"TERRAIN_CAR", content::MoverClass::car},
                                      std::pair{"TERRAIN_OFFROAD", content::MoverClass::offroad}, std::pair{"TERRAIN_TRACKVEHICLE", content::MoverClass::track},
                                      std::pair{"TERRAIN_BOAT", content::MoverClass::boat}, std::pair{"TERRAIN_TRAFFIC", content::MoverClass::traffic}}) {
        host.add_constant(name, static_cast<std::int32_t>(mover));
    }

    host.alive = [this](const Handle& handle) {
        if (handle.type == command_script) return handle.index < commands.size() && handle.generation == part_generation();
        if (handle.type == mission_script) return handle.index < missions.size() && handle.generation == part_generation();
        if (handle.type == virtual_object) return world.navigation && handle.index < world.navigation->areas.size() && handle.generation == part_generation();
        if (handle.type == actor_list) return handle.index < actor_lists.size() && handle.generation == part_generation();
        const Entity entity = entity_of(handle);
        return alive(world, entity) && type_of(kind(entity)) == handle.type;
    };

    // The engine's rewrite gives each object's base constructor the class's and the object's
    // names (inventory section 3). Every object of a command file gets its own command.
    add("CommandScript(const char*, const char*)", [this](HostCall& call) -> Value {
        const std::string name(call.text(1));
        note(world, "enter " + name + "::" + name + "() [load " + std::to_string(loading + 1) + "]");
        const auto index = static_cast<std::uint32_t>(commands.size());
        commands.push_back({name, loading, 0, {}});
        return script::Object{command_script, Handle{command_script, index, part_generation()}};
    });
    add("void CommandScript::SetValidTargets(int)", [this](HostCall& call) -> Value {
        command(call).valid_targets = call.integer(0);
        return {};
    });
    // The other set-up calls of command constructors. They configure the command bar, cursor and
    // which units offer the command, none of which a headless world has, so they are kept on the
    // command as called.
    struct Setter {
        const char* name;
        const char* parameter;
    };
    constexpr Setter setters[]{
        {"SetGroupID", "int"}, {"SetCursor", "const char*"}, {"SetIcon", "const char*"}, {"SetRestrictions", "int"}, {"SetPossibleCallers", "int"},
        {"SetPriority", "int"}, {"SetGroupLeader", "bool"}, {"SetDeselectCaller", "bool"}, {"SetSelfClickActivation", "bool"},
        {"SetHighlightingEnabled", "bool"}, {"SetNeedsCarWithFlagSet", "int"}, {"SetDoubleClickable", "bool"}, {"SetPossibleExists", "int"},
        {"SetPossibleEquipment", "int"}, {"SetKeepAsCurrentCommand", "bool"}, {"SetNeedsConnectedHose", "int"}, {"SetRestrictions2", "int"},
        {"SetActivationByLeftClick", "bool"},
    };
    for (const Setter& setter : setters) {
        add(std::string("void CommandScript::") + setter.name + "(" + setter.parameter + ")", [this, setter](HostCall& call) -> Value {
            const std::string_view parameter = setter.parameter;
            const std::string value = parameter == "int" ? std::to_string(call.integer(0)) : parameter == "bool" ? (call.boolean(0) ? "true" : "false") : std::string(call.text(0));
            command(call).settings.push_back(std::string(setter.name) + "(" + value + ")");
            return {};
        });
    }

    add("MissionScript(const char*, const char*)", [this](HostCall& call) -> Value {
        const std::string name(call.text(1));
        note(world, "enter " + name + "::" + name + "() [load " + std::to_string(loading + 1) + "]");
        const auto index = static_cast<std::uint32_t>(missions.size());
        missions.push_back(name);
        return script::Object{mission_script, Handle{mission_script, index, part_generation()}};
    });

    add("Vector(float, float, float)", [this](HostCall& call) -> Value {
        return make_vector(call, {static_cast<float>(call.real(0)), static_cast<float>(call.real(1)), static_cast<float>(call.real(2))});
    });

    add("int Actor::GetType()", [this](HostCall& call) -> Value { return actor_flag(kind(self(call))); });
    // This world attaches no hoses, so no object has one. Scripts test the ID with > 0.
    add("int GameObject::GetFirehoseID()", [this](HostCall& call) -> Value {
        self(call);
        return 0;
    });
    // Command names compare without case: base scripts name 10 commands in another case, such as
    // putincar (inventory section 3, probe 2).
    add("bool GameObject::HasCommand(const char*)", [this](HostCall& call) -> Value {
        const std::string wanted = lower(call.text(0));
        const auto* held = world.registry.try_get<Commands>(self(call));
        return held && std::ranges::any_of(held->names, [&](const std::string& name) { return lower(name) == wanted; });
    });
    add("void GameObject::PushActionMove(int, Vector, bool)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        if (kind(entity) != Kind::person && kind(entity) != Kind::vehicle) throw HostError(label(world, entity) + " cannot move");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::move, .target = point_of(call.arguments[1]), .flag = call.boolean(2)});
        return {};
    });
    add("void GameObject::PushActionWait(int, float)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const double seconds = call.real(1);
        if (!(seconds >= 0) || seconds > 1e6) throw HostError("a wait of " + number(seconds) + " s");
        push(world, entity, insertion(call.integer(0)), Action{.type = Action::Type::wait, .remaining_ms = static_cast<std::int64_t>(std::llround(seconds * 1000))});
        return {};
    });
    // Deletes the object when the action starts, with the actions queued behind it.
    add("void GameObject::PushActionDeleteOwner(int)", [this](HostCall& call) -> Value {
        push(world, self(call), insertion(call.integer(0)), Action{.type = Action::Type::delete_owner});
        return {};
    });
    // Issues the command when the action starts, with the object as caller, the given target and
    // childID. Scripts use it to run a command after the actions queued before it. Its last
    // argument is kept and printed; its meaning is unknown.
    add("void GameObject::PushActionExecuteCommand(int, const char*, Actor*, int, bool)", [this](HostCall& call) -> Value {
        const Entity entity = self(call);
        const Entity target = object_at(call.handle(2), "the target");
        push(world, entity, insertion(call.integer(0)),
             Action{.type = Action::Type::execute, .flag = call.boolean(4), .command = std::string(call.text(1)), .object = target, .object_label = label(world, target),
                    .child = call.integer(3)});
        return {};
    });
    // A command a script issues runs PushActions alone, with childID 0: neither the valid
    // targets nor CheckPossible or CheckTarget gate it. LA's MoveTo issues DummyPatrol to end a
    // patrol, and DummyPatrol's CheckPossible and CheckTarget return false; 52 LA Dummy commands
    // that scripts issue set no valid targets.
    add("void Game::ExecuteCommand(const char*, GameObject*, Actor*)", [this](HostCall& call) -> Value {
        const Entity target = object_at(call.handle(2), "the target");
        issue_scripted(call.text(0), object_at(call.handle(1), "the caller"), target, label(world, target), 0);
        return {};
    });
    add("void Game::RemoveGameObject(GameObject*)", [this](HostCall& call) -> Value {
        remove_object(world, object_at(call.handle(0), "the object"));
        return {};
    });
    // An object of the prototype, holding the prototype's commands, under the name given and the
    // next free ID. Where the original puts it before a script moves it, and which IDs it gives,
    // are not known (probe 15); here it stands at the origin.
    add("GameObject Game::CreateObject(const char*, const char*)", [this](HostCall& call) -> Value {
        count(created, objects_per_tick, "objects created");
        const std::string prototype(call.text(0));
        std::vector<std::string> held = commands_of(prototype);
        const Entity entity = spawn(world, Identity{.kind = Kind::object, .map_id = world.next_id++, .name = std::string(call.text(1)), .prototype = prototype}, {}, std::move(held));
        note(world, "create " + label(world, entity) + " from " + prototype + " at " + text(world.registry.get<Position>(entity).value));
        // Unturned at the origin, as it stands; an undo frees its body with its slot.
        if (world.collision) {
            if (const std::optional<std::uint32_t> shape = shape_for(prototype, Kind::object)) embody(world, entity, *shape, {1, 0, 0, 0, 1, 0, 0, 0, 1});
        }
        return handle_of(entity);
    });

    // An area's terrain, by a name in Specs/terrain.xml compared without case. Routes asked for
    // before are asked for again; a vehicle already on its way keeps its route, and stops short
    // of an area newly closed to it (chosen without evidence, probe 23).
    add("void Actor::SetVirtualObjectTerrain(const char*)", [this](HostCall& call) -> Value {
        const Handle handle = std::get<script::Object>(call.self).handle;
        if (handle.type != virtual_object) throw HostError(label(world, self(call)) + " is not a virtual object");
        const std::string name(call.text(0));
        const std::int32_t terrain = find_terrain(world.navigation->rules, name);
        if (terrain < 0) throw HostError("no terrain is named '" + name + "'");
        set_terrain(world, handle.index, terrain);
        return {};
    });
    // An object's class of mover. Base missions 8 and 18 call it on persons and objects too.
    add("void GameObject::SetTerrain(int)", [this](HostCall& call) -> Value {
        const std::int32_t value = call.integer(0);
        if (value < 0 || value >= static_cast<std::int32_t>(content::mover_class_count)) throw HostError("terrain class " + std::to_string(value) + " is not a TERRAIN_* constant");
        set_mover(world, self(call), static_cast<content::MoverClass>(value));
        return {};
    });
    // The virtual objects of a name, compared without case, in the map's order. Scripts fetch
    // gates, water areas and spawn markers this way; whether the original also lists objects,
    // paths or triggers of the name is not known (probe 22).
    add("ActorList Game::GetActors(const char*)", [this](HostCall& call) -> Value {
        const std::string name = lower(call.text(0));
        auto found = std::ranges::find(actor_lists, name);
        if (found == actor_lists.end()) found = actor_lists.insert(actor_lists.end(), name);
        const auto index = static_cast<std::uint32_t>(found - actor_lists.begin());
        return script::Object{actor_list, Handle{actor_list, index, part_generation()}};
    });
    add("int ActorList::GetNumActors()", [this](HostCall& call) -> Value { return static_cast<std::int32_t>(listed(call).size()); });
    add("Actor* ActorList::GetActor(int)", [this](HostCall& call) -> Value {
        const std::vector<std::uint32_t> areas = listed(call);
        const std::int32_t i = call.integer(0);
        if (i < 0 || static_cast<std::size_t>(i) >= areas.size()) throw HostError("actor " + std::to_string(i) + " of a list of " + std::to_string(areas.size()));
        return script::Object{actor, Handle{virtual_object, areas[static_cast<std::size_t>(i)], part_generation()}};
    });

    // Decides how a unit reaches the target of a move. This world has no houses to enter or
    // leave and nothing in the way, so a person or vehicle goes straight to the clicked point.
    // Anything else cannot move (chosen without evidence; probe 9).
    add("MoveResult Commands::CheckMoveConditions(GameObject*, Actor*, int)", [this](HostCall& call) -> Value {
        const Entity caller = object_at(call.handle(0), "the caller");
        const Entity target = object_at(call.handle(1), "the target");
        Value result = call.record(move_result);
        auto& fields = std::get<script::Record>(result).store->slots;
        if (kind(caller) != Kind::person && kind(caller) != Kind::vehicle) {
            fields[0] = std::int32_t{MOVE_ABORT};
            return result;
        }
        if (kind(target) != Kind::floor) throw HostError("moving to " + label(world, target) + " is not implemented, only to a point on the floor");
        if (!click) throw HostError("no point on the floor was clicked");
        fields[0] = std::int32_t{MOVE_TO_POSITION};
        fields[1] = make_vector(call, *click);
        return result;
    });

    // Timers belong to the mission (Appendix C lists them under Mission).
    const auto timer = [this](HostCall& call, bool repeat) -> Value {
        const double seconds = call.real(1);
        if (!(seconds >= 0) || seconds > 1e6 || (repeat && seconds <= 0)) throw HostError("a timer of " + number(seconds) + " s");
        start_timer(world, call.text(0), static_cast<float>(seconds), repeat);
        return {};
    };
    add("void Mission::StartSingleTimer(const char*, float)", [timer](HostCall& call) { return timer(call, false); });
    add("void Mission::StartIntervalTimer(const char*, float)", [timer](HostCall& call) { return timer(call, true); });
    add("void Mission::StopTimer(const char*)", [this](HostCall& call) -> Value {
        stop_timer(world, call.text(0));
        return {};
    });
}

Session::Session(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name, jobs::Scheduler* jobs)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.world.jobs = jobs ? jobs : &state.serial;
    // An execute action issues its command as it starts, outside any callback. One past the
    // bound is traced as an error and the action ends without it.
    state.world.execute = [&state](Entity owner, const Action& action) {
        try {
            state.issue_scripted(action.command, owner, action.object, action.object_label, action.child);
        } catch (const HostError& error) {
            note(state.world, "error " + label(state.world, owner) + " action " + std::to_string(action.id) + ": " + error.what());
            state.failed = true;
        }
    };
    state.register_host();
    state_->load_world(std::move(roots), map, map_name);
}

Session::~Session() = default;

void Session::load_world(std::vector<std::filesystem::path> roots, const content::E4mMap& map, std::string_view map_name) {
    if (state_->running > 0) throw std::logic_error("a world cannot be loaded while the session runs scripts");
    state_->load_world(std::move(roots), map, map_name);
}

void Session::unload_world() {
    State& state = *state_;
    if (state.running == 0) {
        state.unload_world();
        return;
    }
    if (!state.unload_asked) note(state.world, "unload asked for");
    state.unload_asked = true;
}

std::uint64_t Session::generation() const { return state_->world.generation; }

void Session::on_host_call(std::function<void(std::string_view signature, const script::HostCall& call)> hook) { state_->on_call = std::move(hook); }

Load& Session::load(std::string_view logical) {
    State& state = *state_;
    const std::uint64_t generation = state.world.generation;
    Load* loaded = nullptr;
    state.guarded([&] { loaded = &state.load(logical); });
    if (state.world.generation != generation) throw std::logic_error("the world was unloaded while " + std::string(logical) + " loaded");
    return *loaded;
}

void Session::load_commands() {
    State& state = *state_;
    state.guarded([&] {
        for (const std::filesystem::path& root : state.roots) {
            const std::filesystem::path directory = root / "Scripts" / "Game" / "Command";
            if (!std::filesystem::is_directory(directory)) continue;
            // Listed in the order NTFS gives, which ignores case.
            std::vector<std::string> names;
            for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
                if (entry.is_regular_file() && lower(entry.path().extension().string()) == ".script") names.push_back(entry.path().filename().string());
            }
            std::ranges::sort(names, [](const std::string& a, const std::string& b) { return std::pair(lower(a), a) < std::pair(lower(b), b); });
            for (const std::string& name : names) {
                try {
                    state.load("mod:Scripts/Game/Command/" + name);
                } catch (const content::Error& error) {
                    note(state.world, std::string("error ") + error.what());
                    continue;
                }
                state.name_commands();
                state.checkpoint();
            }
        }
    });
}

void Session::load_mission(std::string_view logical) {
    State& state = *state_;
    state.guarded([&] {
        const Load& loaded = state.load(logical);
        state.checkpoint();
        if (!loaded.module->errors().empty()) state.failed = true;
        const auto& instances = loaded.module->instances();
        const auto found = std::ranges::find_if(instances, [&](const script::Module::Instance& instance) { return !instance.error && instance.part.handle.type == state.mission_script; });
        if (found == instances.end()) {
            note(state.world, "mission " + std::string(logical) + " has no MissionScript object that constructed");
            state.failed = true;
            return;
        }
        state.mission = state.loads.size() - 1;
        state.mission_object = found->name;
        std::string unused;
        for (const std::string_view callback : mission_callbacks) {
            if (loaded.module->defines(found->name, callback)) unused += (unused.empty() ? "" : ", ") + std::string(callback);
        }
        if (!unused.empty()) note(state.world, "not called by this world: " + found->name + "::" + unused);
        if (loaded.module->defines(found->name, "Start")) state.callback(*state.mission, found->name, "Start", {}, "");
    });
}

void Session::State::queue(Order order) {
    order.number = next_order++;
    const auto after = std::ranges::upper_bound(pending, order.due_ms, {}, &Order::due_ms);
    pending.insert(after, std::move(order));
}

void Session::State::run(const Order& order) {
    // A caller or target deleted between the issue and its tick drops the command (chosen
    // without evidence; probe 7).
    if (!alive(world, order.caller)) {
        note(world, "issue " + order.command + " to " + order.caller_label + ": deleted before the command ran");
        return;
    }
    if (!alive(world, order.target)) {
        note(world, "issue " + order.command + " to " + label(world, order.caller) + ": its target " + order.target_label + " was deleted before the command ran");
        return;
    }
    if (order.command.empty()) {
        note(world, "order " + label(world, order.caller) + " to move to " + text(*order.point));
        push(world, order.caller, Insert::newlist, Action{.type = Action::Type::move, .target = *order.point});
        settle(world);
        return;
    }
    const auto found = by_name.find(lower(order.command));
    if (found == by_name.end()) {
        note(world, "issue " + order.command + " to " + label(world, order.caller) + ": no command of that name is loaded");
        failed = true;
        return;
    }
    const Command& command = commands[found->second];
    const Load& load = loads[command.load];
    const auto* held = world.registry.try_get<Commands>(order.caller);
    const bool holds = held && std::ranges::any_of(held->names, [&](const std::string& name) { return lower(name) == lower(command.name); });
    const std::string caller_text = label(world, order.caller);
    const std::string target_text = order.point ? "floor " + text(*order.point) : label(world, order.target);
    note(world, "issue " + command.name + " [load " + std::to_string(command.load + 1) + " " + load.logical + " from root " + std::to_string(load.root) + "] to " +
                    caller_text + " at " + target_text + (order.scripted ? " child " + std::to_string(order.child) + " from a script" : "") +
                    (holds ? "" : ", which it does not hold"));
    const Value caller_value = handle_of(order.caller);
    const Value target_value = handle_of(order.target);
    const std::vector<Value> arguments{caller_value, target_value, order.child};
    const std::string shown = caller_text + ", " + target_text + ", " + std::to_string(order.child);
    if (order.scripted) {
        if (load.module->defines(command.name, "PushActions")) callback(command.load, command.name, "PushActions", arguments, shown);
        return;
    }
    // A command takes a click only on a kind its constructor named a valid target (chosen without
    // evidence; probe 9).
    if (!(command.valid_targets & actor_flag(kind(order.target)))) {
        note(world, "refused: " + (order.target == floor ? std::string("the floor") : target_text) + " is not one of " + command.name + "'s valid targets");
        return;
    }

    // CheckPossible, then CheckTarget, then PushActions, each with the click (probe 9). Base
    // MoveTo's PushActions reads what its CheckTarget stored, so CheckTarget runs first.
    click = order.point;
    const auto passes = [&](const char* method, std::vector<Value> values, const std::string& text) {
        if (!load.module->defines(command.name, method)) return true;
        const std::optional<Value> result = callback(command.load, command.name, method, std::move(values), text);
        if (!result) return false;
        if (const auto* yes = std::get_if<bool>(&*result)) return *yes;
        return std::holds_alternative<std::int32_t>(*result) && std::get<std::int32_t>(*result) != 0;
    };
    // A callback may delete the caller or the target; the command stops there.
    const auto still = [&] { return alive(world, order.caller) && alive(world, order.target); };
    if (passes("CheckPossible", {caller_value}, caller_text) && still() && passes("CheckTarget", arguments, shown) && still()) {
        callback(command.load, command.name, "PushActions", arguments, shown);
    }
    click.reset();
}

// The order in which things take effect, and the only place it is decided. Simulated time moves
// in ticks of World::step_ms. At the end of each tick, at its time t:
//   0. Routes asked for at the boundary before t are applied, entities in spawn order. The
//      simulation waits here for a job that has not finished, and never applies a route earlier
//      or later, so outcomes do not depend on worker count or thread timing. A route asked for
//      before the topology changed is discarded and asked for again, and waited for here.
//   1. Actions advance to t: each entity's current action progresses, and one that is done
//      finishes and the next starts, entities in spawn order. A move asks for its route when it
//      starts, and moves from the next boundary on.
//   2. Triggers report the persons and vehicles that have come inside since the last check
//      (check_triggers), each to the mission's OnTrigger as it is found.
//   3. Timers due by t fire, earliest due first, then in start order. A timer started while
//      timers fire waits for the next tick.
//   4. Commands stamped t run, in the order issued, each running its callbacks to the end.
//      Commands that scripts issue at t, in any step, run here after those already waiting.
// Actions a callback pushes start when it returns. A pass over entities covers those alive when
// it begins, skips any deleted during it, and leaves any spawned during it to the next pass.
// Nothing depends on container layout or hash order. Scripts, and everything but route jobs,
// run on the caller's thread. Advancing actions before triggers, triggers before timers and all
// three before commands is chosen without evidence (probes 8, 9 and 17).
void Session::State::run_commands() {
    while (!pending.empty() && pending.front().due_ms <= world.now_ms) {
        const Order order = std::move(pending.front());
        pending.erase(pending.begin());
        run(order);
    }
}

void Session::State::tick() {
    const auto start = std::chrono::steady_clock::now();
    const std::chrono::nanoseconds physics_before = world.collision ? world.collision->cost().total : std::chrono::nanoseconds{};
    world.now_ms += world.step_ms;
    if (apply_routes(world) > 0) failed = true;
    advance(world);
    // Jolt's broad phase catches up with the bodies that moved. No body is dynamic, so the step
    // changes nothing a script can observe.
    if (world.collision) world.collision->step(static_cast<float>(world.step_ms) / 1000);
    // A route job running in serial mode, on this thread, may have asked for an unload.
    checkpoint();
    check_triggers(world, [this](const std::string& trigger, Entity entity) { entered(trigger, entity); });
    const std::uint64_t started_before = world.next_timer;
    while (const std::optional<Timer> timer = fire_timer(world, started_before)) fire(*timer);
    run_commands();
    if (!world.collision) return;
    // Measured only. A tick an unload ends early is not counted.
    const std::chrono::nanoseconds physics = world.collision->cost().total - physics_before;
    const std::chrono::nanoseconds rest = std::chrono::steady_clock::now() - start - physics;
    TickCosts& ticks = world.ticks;
    ++ticks.ticks;
    ticks.physics_total += physics;
    ticks.physics_worst = std::max(ticks.physics_worst, physics);
    ticks.rest_total += rest;
    ticks.rest_worst = std::max(ticks.rest_worst, rest);
}

namespace {
// The first tick boundary at or after the time asked for. When the original applies a click
// within its step is not known; this is chosen.
std::int64_t boundary(const World& world, std::optional<std::int64_t> at_ms) {
    const std::int64_t step = world.step_ms;
    const std::int64_t due = at_ms ? (*at_ms + step - 1) / step * step : world.now_ms;
    if (due < world.now_ms) throw std::invalid_argument("a command for " + number(static_cast<double>(*at_ms) / 1000) + " s cannot be issued at " + number(static_cast<double>(world.now_ms) / 1000) + " s");
    return due;
}
}

void Session::issue(std::string_view command, std::string_view caller_name, float x, float y, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    const World& world = state.world;
    const std::int64_t due = boundary(world, at_ms);
    const Entity caller = find_object(caller_name);
    state.queue({.due_ms = due, .number = 0, .command = std::string(command), .caller = caller, .caller_label = label(world, caller), .target = state.floor,
                 .target_label = "floor", .point = Vec3{x, y, state.ground(x, y)}, .child = 0, .scripted = false});
}

void Session::issue(std::string_view command, std::string_view caller_name, std::string_view target_name, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    const World& world = state.world;
    const std::int64_t due = boundary(world, at_ms);
    const Entity caller = find_object(caller_name);
    const Entity target = find_object(target_name);
    state.queue({.due_ms = due, .number = 0, .command = std::string(command), .caller = caller, .caller_label = label(world, caller), .target = target,
                 .target_label = label(world, target), .point = {}, .child = 0, .scripted = false});
}

void Session::move(std::string_view object, float x, float y, std::optional<std::int64_t> at_ms) {
    State& state = *state_;
    const World& world = state.world;
    const std::int64_t due = boundary(world, at_ms);
    const Entity caller = find_object(object);
    if (state.kind(caller) != Kind::person && state.kind(caller) != Kind::vehicle) throw std::runtime_error(label(world, caller) + " cannot move");
    state.queue({.due_ms = due, .number = 0, .command = {}, .caller = caller, .caller_label = label(world, caller), .target = state.floor, .target_label = "floor",
                 .point = Vec3{x, y, state.ground(x, y)}, .child = 0, .scripted = false});
}

void Session::run_until(std::int64_t ms) {
    State& state = *state_;
    state.guarded([&] {
        state.run_commands();
        while (state.world.now_ms < ms) state.tick();
    });
}

std::size_t Session::frame(std::chrono::nanoseconds elapsed, std::int64_t until_ms) {
    State& state = *state_;
    if (elapsed < std::chrono::nanoseconds::zero()) throw std::invalid_argument("a frame cannot take negative time");
    // Paused, commands wait too, so no script runs. Chosen without evidence (probe 8).
    if (state.paused) return 0;
    std::size_t ticks = 0;
    state.guarded([&] {
        state.run_commands();
        const std::chrono::nanoseconds step = std::chrono::milliseconds(state.world.step_ms);
        state.owed = std::min(state.owed + std::min(elapsed, catch_up) * state.speed, catch_up * state.speed);
        while (state.owed >= step && state.world.now_ms < until_ms) {
            state.tick();
            state.owed -= step;
            ++ticks;
        }
    });
    return ticks;
}

void Session::set_paused(bool paused) { state_->paused = paused; }
bool Session::paused() const { return state_->paused; }

void Session::set_speed(int speed) {
    if (speed < 1) throw std::invalid_argument("game speed " + std::to_string(speed) + " is not a positive whole number");
    state_->speed = speed;
}
int Session::speed() const { return state_->speed; }

Entity Session::find_object(std::string_view name) const {
    const World& world = state_->world;
    std::vector<Entity> matches;
    if (name.starts_with('#')) {
        for (const Entity entity : world.spawned) {
            const Identity& identity = world.registry.get<Identity>(entity);
            if (identity.kind != Kind::floor && "#" + std::to_string(identity.map_id) == name) matches.push_back(entity);
        }
    } else if (const auto named = world.names.find(lower(name)); named != world.names.end()) {
        std::ranges::copy_if(named->second, std::back_inserter(matches), [&](Entity entity) { return entity != state_->floor; });
    }
    if (matches.size() != 1) throw std::runtime_error(std::to_string(matches.size()) + " objects are named '" + std::string(name) + "'");
    return matches[0];
}

World& Session::world() { return state_->world; }
const std::vector<Load>& Session::loads() const { return state_->loads; }
const std::vector<Command>& Session::commands() const { return state_->commands; }
const std::map<std::string, std::size_t>& Session::executed() const { return state_->executed; }
bool Session::failed() const { return state_->failed; }

std::string Session::State::target(const Handle& handle) const {
    if (handle.type == 0) return "null";
    if (!host.alive(handle)) return "stale";
    if (handle.type == command_script) return "command " + std::to_string(handle.index);
    if (handle.type == mission_script) return "mission " + std::to_string(handle.index);
    if (handle.type == virtual_object) return "area " + std::to_string(handle.index);
    if (handle.type == actor_list) return "actor list '" + actor_lists[handle.index] + "'";
    return "spawn " + std::to_string(world.registry.get<Identity>(entity_of(handle)).spawn);
}

void Session::State::write(std::string& out, const Value& value) const {
    if (std::holds_alternative<std::monostate>(value)) out += "void";
    else if (const auto* x = std::get_if<bool>(&value)) out += *x ? "true" : "false";
    else if (const auto* x = std::get_if<std::int8_t>(&value)) out += "char " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::int16_t>(&value)) out += "short " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::uint16_t>(&value)) out += "ushort " + std::to_string(*x);
    else if (const auto* x = std::get_if<std::int32_t>(&value)) out += "int " + std::to_string(*x);
    else if (const auto* x = std::get_if<float>(&value)) out += "float " + bits(*x);
    else if (const auto* x = std::get_if<double>(&value)) out += "double " + bits(*x);
    else if (const auto* x = std::get_if<script::String>(&value)) out += x->chars ? "string '" + x->chars->text + "'" : "string null";
    else if (const auto* x = std::get_if<script::CharArray>(&value)) out += "chars " + std::to_string(x->chars->capacity) + " '" + x->chars->text + "'";
    else if (const auto* x = std::get_if<script::Object>(&value)) out += host.type_name(x->type) + " " + target(x->handle);
    else if (const auto* x = std::get_if<script::Pointer>(&value)) out += x->null ? "pointer null" : x->store.expired() ? "pointer dangling" : "pointer " + std::to_string(x->index);
    else {
        const auto* record = std::get_if<script::Record>(&value);
        const script::Store& store = record ? *record->store : *std::get<script::Array>(value).store;
        out += record ? "{" : "[";
        for (std::size_t i = 0; i < store.slots.size(); ++i) {
            if (i > 0) out += ", ";
            write(out, store.slots[i]);
        }
        if (store.base.handle.type != 0) out += "; base " + target(store.base.handle);
        out += record ? "}" : "]";
    }
}

std::string Session::capture() const {
    const State& state = *state_;
    const World& world = state.world;
    const Registry& registry = world.registry;
    constexpr const char* kinds[]{"floor", "object", "house", "open_house", "vehicle", "person"};
    std::string out = "time " + std::to_string(world.now_ms) + " step " + std::to_string(world.step_ms) + " speeds " + bits(world.person_speed) + " " + bits(world.vehicle_speed) + "\n";
    out += "next spawn " + std::to_string(world.next_spawn) + " id " + std::to_string(world.next_id) + " action " + std::to_string(world.next_action) + " timer " +
           std::to_string(world.next_timer) + "\n";
    const auto spawn_of = [&](Entity entity) { return registry.valid(entity) ? std::to_string(registry.get<Identity>(entity).spawn) : std::string("deleted"); };
    for (const Entity entity : world.spawned) {
        const Identity& identity = registry.get<Identity>(entity);
        out += "entity " + std::to_string(identity.spawn) + " " + kinds[static_cast<int>(identity.kind)] + " #" + std::to_string(identity.map_id) + " '" + identity.name + "' '" +
               identity.prototype + "' at " + bits(registry.get<Position>(entity).value);
        if (identity.mover) out += " class " + std::to_string(static_cast<int>(*identity.mover));
        if (const auto* faces = registry.try_get<Faces>(entity)) out += " facing " + bits(faces->value[0]) + " " + bits(faces->value[1]);
        if (const auto* commands = registry.try_get<Commands>(entity)) {
            out += " commands";
            for (const std::string& name : commands->names) out += " '" + name + "'";
        }
        out += "\n";
        if (const auto* waiting = registry.try_get<Waiting>(entity)) {
            out += "  waiting behind " + (waiting->behind ? spawn_of(*waiting->behind) : std::string("none")) + " since " + std::to_string(waiting->since_ms) + " through";
            for (const Entity other : waiting->through) out += " " + spawn_of(other);
            out += "\n";
        }
        if (const auto* following = registry.try_get<PathFollow>(entity)) {
            out += "  path '" + world.navigation->paths[following->path].name + "'" + (following->reverse ? " reverse" : " forward") + " next " + std::to_string(following->next) + "\n";
        }
        if (const auto* actions = registry.try_get<Actions>(entity)) {
            for (const Action& action : actions->queue) {
                out += "  action " + std::to_string(action.id);
                switch (action.type) {
                case Action::Type::move: out += " move to " + bits(action.target) + (action.flag ? " flag true" : " flag false"); break;
                case Action::Type::wait: out += " wait " + std::to_string(action.remaining_ms); break;
                case Action::Type::execute:
                    out += " execute '" + action.command + "' target " + spawn_of(action.object) + " child " + std::to_string(action.child) + (action.flag ? " flag true" : " flag false");
                    break;
                case Action::Type::delete_owner: out += " delete owner"; break;
                }
                if (action.started) out += " started " + std::to_string(action.started_ms) + " from " + bits(action.from);
                if (action.route && !action.route->via.empty()) {
                    out += (action.route->by_street ? " street next " : " ground next ") + std::to_string(action.next);
                    for (const Vec3& point : action.route->via) out += " via " + bits(point);
                }
                out += "\n";
            }
        }
    }
    if (world.navigation) {
        for (std::size_t i = 0; i < world.navigation->areas.size(); ++i) {
            const std::int32_t terrain = (*world.terrains)[i];
            out += "area " + std::to_string(i) + " '" + world.navigation->areas[i].name + "' terrain " +
                   (terrain < 0 ? std::string("none") : "'" + world.navigation->rules[static_cast<std::size_t>(terrain)].name + "'") + "\n";
        }
    }
    for (std::size_t i = 0; i < world.triggers.size(); ++i) {
        out += "trigger " + std::to_string(i) + " '" + world.triggers[i].name + "' inside";
        for (const Entity entity : world.triggers[i].inside) out += " " + spawn_of(entity);
        out += "\n";
    }
    std::vector<const Timer*> timers;
    for (const Timer& timer : world.timers) timers.push_back(&timer);
    std::ranges::sort(timers, {}, &Timer::order);
    for (const Timer* timer : timers) {
        out += "timer " + std::to_string(timer->order) + " '" + timer->name + "' due " + std::to_string(timer->due_ms) + " period " + std::to_string(timer->period_ms) +
               (timer->repeat ? " interval\n" : " single\n");
    }
    for (const State::Order& order : state.pending) {
        out += "pending " + std::to_string(order.due_ms) + " '" + order.command + "' caller " + spawn_of(order.caller);
        out += order.point ? " at " + bits(*order.point) : " target " + spawn_of(order.target);
        out += order.scripted ? " child " + std::to_string(order.child) + " from a script\n" : "\n";
    }
    for (std::size_t i = 0; i < state.commands.size(); ++i) {
        const Command& command = state.commands[i];
        out += "command " + std::to_string(i) + " '" + command.name + "' load " + std::to_string(command.load + 1) + " targets " + std::to_string(command.valid_targets);
        for (const std::string& setting : command.settings) out += " " + setting;
        out += "\n";
    }
    if (state.mission) out += "mission load " + std::to_string(*state.mission + 1) + " '" + state.mission_object + "'\n";
    for (std::size_t i = 0; i < state.loads.size(); ++i) {
        out += "load " + std::to_string(i + 1) + " '" + state.loads[i].logical + "' root " + std::to_string(state.loads[i].root) + "\n";
        for (const auto& [name, value] : state.loads[i].module->variables()) {
            out += "  " + name + " = ";
            state.write(out, value);
            out += "\n";
        }
    }
    return out;
}

std::uint64_t digest(std::string_view bytes) {
    std::uint64_t hash = 0xcbf29ce484222325u;
    for (const char c : bytes) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3u;
    }
    return hash;
}

namespace {
// A capture line's words, a quoted name kept whole with any spaces in it.
std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < line.size();) {
        if (line[i] == ' ') {
            ++i;
            continue;
        }
        std::size_t end = i;
        if (line[i] == '\'') end = std::min(line.find('\'', i + 1), line.size() - 1) + 1;
        end = std::min(line.find(' ', end), line.size());
        out.push_back(line.substr(i, end - i));
        i = end;
    }
    return out;
}

// The value of a float or double written as its bits, and what follows them, such as ',' or '}'.
std::optional<double> written(std::string_view word, std::string_view& rest) {
    std::size_t digits = 0;
    while (digits < word.size() && std::isxdigit(static_cast<unsigned char>(word[digits]))) ++digits;
    rest = word.substr(digits);
    if (digits == 8) {
        std::uint32_t value = 0;
        std::from_chars(word.data(), word.data() + 8, value, 16);
        return std::bit_cast<float>(value);
    }
    if (digits == 16) {
        std::uint64_t value = 0;
        std::from_chars(word.data(), word.data() + 16, value, 16);
        return std::bit_cast<double>(value);
    }
    return std::nullopt;
}

std::string compare_line(std::string_view a, std::string_view b) {
    const std::string differ = "'" + std::string(a) + "' against '" + std::string(b) + "'";
    const std::vector<std::string_view> x = words(a), y = words(b);
    if (x.size() != y.size()) return differ;
    int floats = 0;  // How many of the next words are floats written as bits.
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (floats > 0) {
            --floats;
            std::string_view x_rest, y_rest;
            const std::optional<double> u = written(x[i], x_rest), v = written(y[i], y_rest);
            if (u && v && x_rest == y_rest) {
                if (x[i] != y[i] && !(std::abs(*u - *v) <= position_tolerance)) return differ + ": " + number(*u) + " and " + number(*v) + " differ by more than " + number(position_tolerance);
                continue;
            }
        }
        if (x[i] != y[i]) return differ;
        std::string_view word = x[i];
        while (!word.empty() && (word.front() == '{' || word.front() == '[')) word.remove_prefix(1);
        if (word == "at" || word == "to" || word == "from" || word == "via") floats = 3;
        else if (word == "speeds" || word == "facing") floats = 2;
        else if (word == "float" || word == "double") floats = 1;
    }
    return {};
}
}

std::string compare_captures(std::string_view expected, std::string_view actual) {
    for (std::size_t line = 1; !expected.empty() || !actual.empty(); ++line) {
        const std::size_t a = std::min(expected.find('\n'), expected.size()), b = std::min(actual.find('\n'), actual.size());
        if (const std::string why = compare_line(expected.substr(0, a), actual.substr(0, b)); !why.empty()) return "line " + std::to_string(line) + ": " + why;
        expected.remove_prefix(std::min(a + 1, expected.size()));
        actual.remove_prefix(std::min(b + 1, actual.size()));
    }
    return {};
}
}
