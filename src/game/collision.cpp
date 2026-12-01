#include "game/collision.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace game {
namespace {
// Two layers: objects stand still, persons and vehicles move. Queries look at movers only.
constexpr JPH::ObjectLayer still_layer = 0, mover_layer = 1;
const JPH::BroadPhaseLayer still_broad(0), mover_broad(1);

class Layers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return layer == mover_layer ? mover_broad : still_broad; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override { return layer == mover_broad ? "movers" : "still"; }
#endif
};

// No body is dynamic, so no pair ever makes a contact; every layer may meet every other.
class AnyLayer final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::BroadPhaseLayer) const override { return true; }
};
class AnyPair final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::ObjectLayer) const override { return true; }
};

// Jolt's allocator, factory and shape types, once for the process.
void register_jolt() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

// Room for every placed object of the largest installed map, about 7,000, and for what scripts
// create later. Adding past it throws.
constexpr JPH::uint max_bodies = 65536;

// Map units to Jolt's units, exactly.
JPH::Vec3 metres(float x, float y, float z) { return JPH::Vec3(x * metres_per_unit, y * metres_per_unit, z * metres_per_unit); }
JPH::Vec3 metres(Vec3 point) { return metres(point[0], point[1], point[2]); }

// The rotation whose rows are given, or none if they are not one within 1/100: a placed object's
// values that are not a rotation leave its body unturned.
JPH::Quat rotation_of(const std::array<float, 9>& rows) {
    double worst = 0;
    for (std::size_t a = 0; a < 3; ++a) {
        for (std::size_t b = 0; b < 3; ++b) {
            double dot = 0;
            for (std::size_t r = 0; r < 3; ++r) {
                const double product = static_cast<double>(rows[r * 3 + a]) * rows[r * 3 + b];
                dot += product;
            }
            worst = std::max(worst, std::abs(dot - (a == b ? 1.0 : 0.0)));
        }
    }
    const JPH::Mat44 matrix(JPH::Vec4(rows[0], rows[3], rows[6], 0), JPH::Vec4(rows[1], rows[4], rows[7], 0), JPH::Vec4(rows[2], rows[5], rows[8], 0), JPH::Vec4(0, 0, 0, 1));
    if (worst > 0.01 || matrix.GetDeterminant3x3() <= 0) return JPH::Quat::sIdentity();
    return matrix.GetQuaternion().Normalized();
}

// The turn about z that takes x onto a facing, from half-angle formulas, so that no sine or
// cosine of the C library is called.
JPH::Quat rotation_of(Facing facing) {
    const float cosine = std::sqrt(std::max(0.0f, (1 + facing[0]) / 2));
    float sine = std::sqrt(std::max(0.0f, (1 - facing[0]) / 2));
    if (facing[1] < 0) sine = -sine;
    return JPH::Quat(0, 0, sine, cosine).Normalized();
}

JPH::RefConst<JPH::Shape> made(const JPH::ShapeSettings& settings) {
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) throw std::runtime_error("Jolt refused a shape: " + std::string(result.GetError()));
    return result.Get();
}

JPH::Ref<JPH::ShapeSettings> box(const content::RouterBox& box) {
    // A geom with no extent gets half a unit, as Jolt's boxes need a size.
    const JPH::Vec3 half = metres(std::max(box.half[0], 0.5f), std::max(box.half[1], 0.5f), std::max(box.half[2], 0.5f));
    return new JPH::BoxShapeSettings(half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin()));
}

JPH::RefConst<JPH::Shape> jolt_shape(const BodyShape& shape) {
    if (shape.boxes.empty()) {
        // Jolt's cylinder runs along y; a quarter turn about x stands it on z.
        const float half_height = shape.height / 2 * metres_per_unit, radius = shape.radius * metres_per_unit;
        const float root_half = std::sqrt(0.5f);
        const JPH::Ref<JPH::ShapeSettings> cylinder = new JPH::CylinderShapeSettings(half_height, radius, std::min({JPH::cDefaultConvexRadius, half_height, radius}));
        return made(JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0, 0, half_height), JPH::Quat(root_half, 0, 0, root_half), cylinder));
    }
    if (shape.boxes.size() == 1) return made(JPH::RotatedTranslatedShapeSettings(metres(shape.boxes[0].centre), rotation_of(shape.boxes[0].rotation), box(shape.boxes[0])));
    JPH::StaticCompoundShapeSettings compound;
    for (const content::RouterBox& part : shape.boxes) compound.AddShape(metres(part.centre), rotation_of(part.rotation), box(part));
    return made(compound);
}

// Times a call into Jolt.
struct Timed {
    PhysicsCost& cost;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~Timed() { cost.total += std::chrono::steady_clock::now() - start; }
};
}

struct Collision::State {
    Layers layers;
    AnyLayer any_layer;
    AnyPair any_pair;
    JPH::PhysicsSystem system;
    JPH::TempAllocatorMalloc temp;
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    std::vector<BodyShape> shapes;
    std::vector<JPH::RefConst<JPH::Shape>> made;
    std::size_t movers = 0, stills = 0;
    PhysicsCost cost;
};

Collision::Collision() {
    register_jolt();
    state_ = std::make_unique<State>();
    // Few body pairs and contacts: none is made while no body is dynamic.
    state_->system.Init(max_bodies, 0, 1024, 1024, state_->layers, state_->any_layer, state_->any_pair);
}

Collision::~Collision() {
    JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    JPH::BodyIDVector all;
    state_->system.GetBodies(all);
    for (const JPH::BodyID& id : all) {
        bodies.RemoveBody(id);
        bodies.DestroyBody(id);
    }
}

std::uint32_t Collision::shape(const BodyShape& shape) {
    state_->made.push_back(jolt_shape(shape));
    state_->shapes.push_back(shape);
    return static_cast<std::uint32_t>(state_->shapes.size() - 1);
}

const BodyShape& Collision::shape_of(std::uint32_t shape) const { return state_->shapes.at(shape); }

std::uint32_t Collision::add(std::uint64_t entity, std::uint32_t shape, bool mover, Vec3 position, const std::array<float, 9>& rotation, Facing facing) {
    const Timed timed{state_->cost};
    JPH::BodyCreationSettings settings(state_->made.at(shape), metres(position), mover ? rotation_of(facing) : rotation_of(rotation),
                                       mover ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static, mover ? mover_layer : still_layer);
    settings.mUserData = entity;
    const JPH::BodyID id = state_->system.GetBodyInterfaceNoLock().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    if (id.IsInvalid()) throw std::runtime_error("Jolt holds " + std::to_string(max_bodies) + " bodies and can take no more");
    ++(mover ? state_->movers : state_->stills);
    return id.GetIndexAndSequenceNumber();
}

void Collision::remove(std::uint32_t body) {
    const Timed timed{state_->cost};
    JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    const JPH::BodyID id(body);
    --(bodies.GetObjectLayer(id) == mover_layer ? state_->movers : state_->stills);
    bodies.RemoveBody(id);
    bodies.DestroyBody(id);
}

void Collision::move(std::uint32_t body, Vec3 position, Facing facing) {
    const Timed timed{state_->cost};
    state_->system.GetBodyInterfaceNoLock().SetPositionAndRotation(JPH::BodyID(body), metres(position), rotation_of(facing), JPH::EActivation::DontActivate);
}

void Collision::step(float seconds) {
    const auto start = std::chrono::steady_clock::now();
    {
        const Timed timed{state_->cost};
        if (const JPH::EPhysicsUpdateError error = state_->system.Update(seconds, 1, &state_->temp, &state_->jobs); error != JPH::EPhysicsUpdateError::None) {
            throw std::runtime_error("Jolt's step failed with error " + std::to_string(static_cast<int>(error)));
        }
    }
    ++state_->cost.steps;
    state_->cost.worst_step = std::max<std::chrono::nanoseconds>(state_->cost.worst_step, std::chrono::steady_clock::now() - start);
}

std::vector<Collision::Hit> Collision::sweep(std::uint32_t body, Facing facing, const std::array<double, 3>& way, const std::function<bool(std::uint64_t entity)>& counts) {
    const Timed timed{state_->cost};
    ++state_->cost.casts;
    const JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    const JPH::BodyID id(body);
    const JPH::RMat44 start = JPH::RMat44::sRotationTranslation(rotation_of(facing), bodies.GetPosition(id));
    const JPH::Vec3 direction = metres(static_cast<float>(way[0]), static_cast<float>(way[1]), static_cast<float>(way[2]));
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(bodies.GetShape(id), JPH::Vec3::sOne(), start, direction);
    JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector;
    state_->system.GetNarrowPhaseQueryNoLock().CastShape(cast, JPH::ShapeCastSettings(), JPH::RVec3::sZero(), collector, JPH::SpecifiedBroadPhaseLayerFilter(mover_broad),
                                                          JPH::SpecifiedObjectLayerFilter(mover_layer), JPH::IgnoreSingleBodyFilter(id));
    double length = 0;
    for (const double part : way) {
        const double square = part * part;
        length += square;
    }
    length = std::sqrt(length);
    // A compound shape can be hit once for each of its parts; the nearest counts.
    std::map<std::uint64_t, double> nearest;
    for (const JPH::ShapeCastResult& hit : collector.mHits) {
        // A hit at the start is a shape it overlaps already.
        if (hit.mFraction <= 0) continue;
        const std::uint64_t entity = bodies.GetUserData(hit.mBodyID2);
        if (!counts(entity)) continue;
        const double distance = static_cast<double>(hit.mFraction) * length;
        const auto [found, added] = nearest.try_emplace(entity, distance);
        if (!added) found->second = std::min(found->second, distance);
    }
    std::vector<Hit> hits;
    for (const auto& [entity, distance] : nearest) hits.push_back({entity, distance});
    return hits;
}

std::size_t Collision::movers() const { return state_->movers; }
std::size_t Collision::stills() const { return state_->stills; }
std::size_t Collision::shapes() const { return state_->shapes.size(); }
const PhysicsCost& Collision::cost() const { return state_->cost; }

Facing facing_of(const std::array<float, 9>& rotation) {
    const auto facing = facing_along({rotation[0], rotation[3], 0});
    return facing ? *facing : Facing{1, 0};
}

std::optional<Facing> facing_along(const std::array<double, 3>& way) {
    double length = way[0] * way[0];
    const double y = way[1] * way[1];
    length += y;
    length = std::sqrt(length);
    if (length == 0) return std::nullopt;
    return Facing{static_cast<float>(way[0] / length), static_cast<float>(way[1] / length)};
}
}
