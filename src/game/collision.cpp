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
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>

namespace game {
namespace {
// Two layers: objects stand still or fall, persons and vehicles move. Queries look at movers
// only, so no mover halts for a falling object or the ground (chosen without evidence, probe 28).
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

// Every layer may meet every other. Jolt makes contacts only where a body is dynamic: a falling
// object meets the ground, objects, persons and vehicles.
class AnyLayer final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::BroadPhaseLayer) const override { return true; }
};
class AnyPair final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::ObjectLayer) const override { return true; }
};

// The user data of the ground's body, which is no entity.
constexpr std::uint64_t ground_entity = ~std::uint64_t{0};

using BodyPair = std::pair<std::uint32_t, std::uint32_t>;

// The pairs of bodies Jolt finds touching during a step, as their identifiers, the lesser first;
// and the collision modes that keep bodies from meeting or from being stopped by what they meet.
class Touches final : public JPH::ContactListener {
public:
    JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult&) override {
        const CollisionMode x = mode(a), y = mode(b);
        const bool ground = a.GetUserData() == ground_entity || b.GetUserData() == ground_entity;
        if (x == CollisionMode::none || y == CollisionMode::none || (ground && (x == CollisionMode::no_world || y == CollisionMode::no_world))) {
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        }
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&, JPH::ContactSettings& settings) override { add(a, b, settings); }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold&, JPH::ContactSettings& settings) override { add(a, b, settings); }
    std::set<BodyPair> pairs;
    // Both read only while Jolt steps.
    std::map<std::uint32_t, CollisionMode> modes;
    std::set<std::uint32_t> throwing;

private:
    CollisionMode mode(const JPH::Body& body) const {
        const auto found = modes.find(body.GetID().GetIndexAndSequenceNumber());
        return found == modes.end() ? CollisionMode::all : found->second;
    }
    void add(const JPH::Body& a, const JPH::Body& b, JPH::ContactSettings& settings) {
        // A touch without response is reported and stops nothing, as a sensor's.
        if (mode(a) == CollisionMode::no_response || mode(b) == CollisionMode::no_response) settings.mIsSensor = true;
        const std::uint32_t x = a.GetID().GetIndexAndSequenceNumber(), y = b.GetID().GetIndexAndSequenceNumber();
        if (throwing.contains(x) || throwing.contains(y)) settings.mCombinedRestitution = (1 + settings.mCombinedRestitution) / 2;
        const std::scoped_lock lock(mutex_);
        pairs.emplace(std::min(x, y), std::max(x, y));
    }
    std::mutex mutex_;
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

// The prototypes' geoms give a friction, 30 on the debris of mission 01 and 100 on its barrel, and
// mission 14 sets 9,000,000 on waggons that must not slide. Where two bodies touch, a hundredth of
// their sum is the coefficient, and the ground counts as 100: in the third probe run debris slid
// down a plate at 43 degrees as with a coefficient of about 0.5, and barrels of 30, 100 and
// 9,000,000 pushed along the ground at about 70 units a second all stopped within 2 units.
float jolt_friction(float friction) { return std::clamp(friction / 100, 0.0f, 1e5f); }
constexpr float ground_friction = 1;

// A falling body of a shape for an entity, where it stands.
JPH::BodyCreationSettings falling_settings(const JPH::RefConst<JPH::Shape>& shape, const content::PhysicsMaterial& material, JPH::RVec3Arg position, JPH::QuatArg rotation,
                                           std::uint64_t entity) {
    JPH::BodyCreationSettings settings(shape, position, rotation, JPH::EMotionType::Dynamic, still_layer);
    settings.mUserData = entity;
    // Thin debris falls far in a 50 ms step; a cast keeps it from passing through what it meets.
    settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    // The prototypes' geoms give a mass, which GetPhysicsMass answers in the original too, a
    // friction (jolt_friction) and a bounce, taken as restitution. Without a mass Jolt's density
    // of 1,000 kg per cubic metre gives one (chosen without evidence, probe 28).
    settings.mFriction = jolt_friction(material.friction);
    settings.mRestitution = std::clamp(material.bounce, 0.0f, 1.0f);
    settings.mLinearDamping = 0;  // Nothing slows a fall on the original.
    if (material.mass > 0) {
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = material.mass;
    }
    return settings;
}

JPH::RefConst<JPH::Shape> made(const JPH::ShapeSettings& settings) {
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) throw std::runtime_error("Jolt refused a shape: " + std::string(result.GetError()));
    return result.Get();
}

JPH::Ref<JPH::ShapeSettings> box(const content::RouterBox& box) {
    // A geom with no extent gets half a unit, as Jolt's boxes need a size.
    const JPH::Vec3 half = metres(std::max(box.half[0], 0.5f), std::max(box.half[1], 0.5f), std::max(box.half[2], 0.5f));
    if (box.round) {
        // Jolt's cylinder runs along y; a quarter turn about x stands it on z.
        const float root_half = std::sqrt(0.5f);
        return new JPH::RotatedTranslatedShapeSettings(JPH::Vec3::sZero(), JPH::Quat(root_half, 0, 0, root_half),
                                                       new JPH::CylinderShapeSettings(half.GetZ(), half.GetX(), std::min(JPH::cDefaultConvexRadius, half.ReduceMin())));
    }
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
    Touches touches;
    std::set<BodyPair> touching;  // After the last step.
    std::set<std::uint32_t> falling;  // The falling bodies' identifiers.
    // Bodies get their identifiers here rather than from Jolt, by Jolt's own rule: the index freed
    // last is reused first with its sequence number one up, else the next new index. A restored
    // world then gives the bodies made after it the identifiers they would have had.
    std::vector<std::uint8_t> sequences;
    std::vector<std::uint32_t> freed;

    JPH::BodyID make(const JPH::BodyCreationSettings& settings, JPH::EActivation activation) {
        if (freed.empty() && sequences.size() == max_bodies) throw std::runtime_error("Jolt holds " + std::to_string(max_bodies) + " bodies and can take no more");
        std::uint32_t index = static_cast<std::uint32_t>(sequences.size());
        if (freed.empty()) {
            sequences.push_back(0);
        } else {
            index = freed.back();
            freed.pop_back();
        }
        const JPH::BodyID id(index, ++sequences[index]);
        JPH::BodyInterface& bodies = system.GetBodyInterfaceNoLock();
        if (!bodies.CreateBodyWithID(id, settings)) throw std::runtime_error("Jolt refused body " + std::to_string(id.GetIndexAndSequenceNumber()));
        bodies.AddBody(id, activation);
        return id;
    }
    void unmake(JPH::BodyID id) {
        JPH::BodyInterface& bodies = system.GetBodyInterfaceNoLock();
        bodies.RemoveBody(id);
        bodies.DestroyBody(id);
        freed.push_back(id.GetIndex());
    }
};

Collision::Collision() {
    register_jolt();
    state_ = std::make_unique<State>();
    // Few body pairs and contacts: they are made only where an object falls.
    state_->system.Init(max_bodies, 0, 1024, 1024, state_->layers, state_->any_layer, state_->any_pair);
    // Barrels fell by 490.5 units a second squared in the third probe run, down the map's z.
    state_->system.SetGravity(JPH::Vec3(0, 0, -490.5f * metres_per_unit));
    state_->system.SetContactListener(&state_->touches);
    state_->system.SetCombineFriction([](const JPH::Body& a, const JPH::SubShapeID&, const JPH::Body& b, const JPH::SubShapeID&) { return a.GetFriction() + b.GetFriction(); });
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
    settings.mFriction = jolt_friction(state_->shapes[shape].material.friction);
    const JPH::BodyID id = state_->make(settings, JPH::EActivation::DontActivate);
    ++(mover ? state_->movers : state_->stills);
    return id.GetIndexAndSequenceNumber();
}

void Collision::remove(std::uint32_t body) {
    const Timed timed{state_->cost};
    const JPH::BodyID id(body);
    --(state_->system.GetBodyInterfaceNoLock().GetObjectLayer(id) == mover_layer ? state_->movers : state_->stills);
    state_->falling.erase(body);
    state_->unmake(id);
}

void Collision::move(std::uint32_t body, Vec3 position, Facing facing) {
    const Timed timed{state_->cost};
    JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    if (state_->falling.contains(body)) bodies.SetPosition(JPH::BodyID(body), metres(position), JPH::EActivation::DontActivate);
    else bodies.SetPositionAndRotation(JPH::BodyID(body), metres(position), rotation_of(facing), JPH::EActivation::DontActivate);
}

void Collision::ground(const Heights& heights) {
    const Timed timed{state_->cost};
    const std::uint32_t count = heights.columns;
    if (count < 2 || heights.rows != count || heights.values.size() != std::size_t{count} * count) {
        throw std::runtime_error("the ground's grid of " + std::to_string(heights.columns) + " by " + std::to_string(heights.rows) + " heights is not square");
    }
    // In metres, as navigation's ground_height reads the grid. Jolt takes 4 samples a side at the
    // least; a smaller grid, as tests author, is padded with samples that hold no ground.
    const std::uint32_t side = std::max(count, 4u);
    std::vector<float> samples(std::size_t{side} * side, JPH::HeightFieldShapeConstants::cNoCollisionValue);
    for (std::uint32_t row = 0; row < count; ++row) {
        for (std::uint32_t column = 0; column < count; ++column) {
            samples[std::size_t{row} * side + column] = (static_cast<float>(heights.values[std::size_t{row} * count + column]) / 16 - 2032) * metres_per_unit;
        }
    }
    // Jolt's height field lies in its x and z with heights along y. A quarter turn about x stands
    // it on the map's z, its z along the map's -y, so that its first row lies at the largest y.
    const float cell = 32768.0f / static_cast<float>(count - 1) * metres_per_unit, half = 16384 * metres_per_unit;
    const JPH::HeightFieldShapeSettings field(samples.data(), JPH::Vec3(-half, 0, -half), JPH::Vec3(cell, 1, cell), side);
    const float root_half = std::sqrt(0.5f);
    JPH::BodyCreationSettings settings(made(field), JPH::RVec3::sZero(), JPH::Quat(root_half, 0, 0, root_half), JPH::EMotionType::Static, still_layer);
    settings.mUserData = ground_entity;
    settings.mFriction = ground_friction;
    state_->make(settings, JPH::EActivation::DontActivate);
}

std::uint32_t Collision::fall(std::uint32_t body, std::uint32_t shape) {
    const Timed timed{state_->cost};
    JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    const JPH::BodyID old(body);
    const JPH::BodyCreationSettings settings =
        falling_settings(state_->made.at(shape), state_->shapes[shape].material, bodies.GetPosition(old), bodies.GetRotation(old), bodies.GetUserData(old));
    state_->unmake(old);
    const JPH::BodyID id = state_->make(settings, JPH::EActivation::Activate);
    state_->falling.insert(id.GetIndexAndSequenceNumber());
    return id.GetIndexAndSequenceNumber();
}

std::uint32_t Collision::still(std::uint32_t body, std::uint32_t shape) {
    const Timed timed{state_->cost};
    const JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    const JPH::BodyID old(body);
    JPH::BodyCreationSettings settings(state_->made.at(shape), bodies.GetPosition(old), bodies.GetRotation(old), JPH::EMotionType::Static, still_layer);
    settings.mUserData = bodies.GetUserData(old);
    settings.mFriction = bodies.GetFriction(old);
    state_->falling.erase(body);
    state_->unmake(old);
    return state_->make(settings, JPH::EActivation::DontActivate).GetIndexAndSequenceNumber();
}

void Collision::wake(std::uint32_t body) { state_->system.GetBodyInterfaceNoLock().ActivateBody(JPH::BodyID(body)); }

void Collision::push(std::uint32_t body, Vec3 point, Vec3 impulse) {
    const Timed timed{state_->cost};
    state_->system.GetBodyInterfaceNoLock().AddImpulse(JPH::BodyID(body), metres(impulse), metres(point));
}

Vec3 Collision::speed(std::uint32_t body) const {
    const JPH::Vec3 speed = state_->system.GetBodyInterfaceNoLock().GetLinearVelocity(JPH::BodyID(body)) / metres_per_unit;
    return {speed.GetX(), speed.GetY(), speed.GetZ()};
}

void Collision::set_speed(std::uint32_t body, Vec3 speed) {
    const Timed timed{state_->cost};
    state_->system.GetBodyInterfaceNoLock().SetLinearVelocity(JPH::BodyID(body), metres(speed));
}

float Collision::mass(std::uint32_t body) const {
    const JPH::BodyLockRead lock(state_->system.GetBodyLockInterfaceNoLock(), JPH::BodyID(body));
    return 1 / lock.GetBody().GetMotionProperties()->GetInverseMass();
}

void Collision::set_friction(std::uint32_t body, float friction) {
    const Timed timed{state_->cost};
    state_->system.GetBodyInterfaceNoLock().SetFriction(JPH::BodyID(body), jolt_friction(friction));
}

void Collision::set_modes(std::map<std::uint32_t, CollisionMode> modes, std::set<std::uint32_t> throwing) {
    state_->touches.modes = std::move(modes);
    state_->touches.throwing = std::move(throwing);
}

Pose Collision::pose(std::uint32_t body) const {
    const JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
    const JPH::BodyID id(body);
    const JPH::RVec3 at = bodies.GetPosition(id);
    const JPH::Quat turn = bodies.GetRotation(id);
    // Exact, as metres_per_unit is a power of two.
    const auto units = [](float metres) { return metres / metres_per_unit; };
    return {{units(at.GetX()), units(at.GetY()), units(at.GetZ())}, {turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW()}, !bodies.IsActive(id)};
}

Collision::Touched Collision::step(float seconds) {
    const auto start = std::chrono::steady_clock::now();
    Touched touched;
    {
        const Timed timed{state_->cost};
        state_->touches.pairs.clear();
        if (const JPH::EPhysicsUpdateError error = state_->system.Update(seconds, 1, &state_->temp, &state_->jobs); error != JPH::EPhysicsUpdateError::None) {
            throw std::runtime_error("Jolt's step failed with error " + std::to_string(static_cast<int>(error)));
        }
        const JPH::BodyInterface& bodies = state_->system.GetBodyInterfaceNoLock();
        std::set<BodyPair> now = std::move(state_->touches.pairs);
        for (const BodyPair& pair : now) {
            const std::uint64_t a = bodies.GetUserData(JPH::BodyID(pair.first)), b = bodies.GetUserData(JPH::BodyID(pair.second));
            if (a == ground_entity || b == ground_entity) touched.grounded.push_back(a == ground_entity ? b : a);
            else if (!state_->touching.contains(pair)) touched.began.emplace_back(a, b);
        }
        // Jolt calls nothing for a sleeping body's contacts. A pair whose bodies both still
        // exist and neither of which is awake touches as it did.
        for (const BodyPair& pair : state_->touching) {
            const JPH::BodyID a(pair.first), b(pair.second);
            if (bodies.IsAdded(a) && bodies.IsAdded(b) && !bodies.IsActive(a) && !bodies.IsActive(b)) now.insert(pair);
        }
        state_->touching = std::move(now);
        state_->touches.pairs.clear();
    }
    ++state_->cost.steps;
    state_->cost.worst_step = std::max<std::chrono::nanoseconds>(state_->cost.worst_step, std::chrono::steady_clock::now() - start);
    return touched;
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
    // Jolt leaves out a shape overlapped at the start that the way leads out of, unless told to
    // count back faces.
    JPH::ShapeCastSettings settings;
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
    state_->system.GetNarrowPhaseQueryNoLock().CastShape(cast, settings, JPH::RVec3::sZero(), collector, JPH::SpecifiedBroadPhaseLayerFilter(mover_broad),
                                                          JPH::SpecifiedObjectLayerFilter(mover_layer), JPH::IgnoreSingleBodyFilter(id));
    double length = 0;
    for (const double part : way) {
        const double square = part * part;
        length += square;
    }
    length = std::sqrt(length);
    // A compound shape can be hit once for each of its parts; the nearest counts. A hit at the
    // start is a shape it overlaps already.
    std::map<std::uint64_t, double> nearest;
    for (const JPH::ShapeCastResult& hit : collector.mHits) {
        const std::uint64_t entity = bodies.GetUserData(hit.mBodyID2);
        if (!counts(entity)) continue;
        const double distance = hit.mFraction <= 0 ? 0.0 : static_cast<double>(hit.mFraction) * length;
        const auto [found, added] = nearest.try_emplace(entity, distance);
        if (!added) found->second = std::min(found->second, distance);
    }
    std::vector<Hit> hits;
    for (const auto& [entity, distance] : nearest) hits.push_back({entity, distance, distance == 0});
    return hits;
}

std::size_t Collision::movers() const { return state_->movers; }
std::size_t Collision::stills() const { return state_->stills; }
std::size_t Collision::shapes() const { return state_->shapes.size(); }
const PhysicsCost& Collision::cost() const { return state_->cost; }

CollisionState Collision::state() const {
    const State& state = *state_;
    const JPH::BodyInterface& bodies = state.system.GetBodyInterfaceNoLock();
    CollisionState saved{.shapes = state.shapes, .ground = {}, .bodies = {}, .sequences = state.sequences, .freed = state.freed, .touching = {state.touching.begin(), state.touching.end()}, .jolt = {}};
    std::map<const JPH::Shape*, std::uint32_t> shapes;
    for (std::size_t i = 0; i < state.made.size(); ++i) shapes.emplace(state.made[i].GetPtr(), static_cast<std::uint32_t>(i));
    JPH::BodyIDVector all;
    state.system.GetBodies(all);
    for (const JPH::BodyID& id : all) {
        const std::uint64_t entity = bodies.GetUserData(id);
        if (entity == ground_entity) {
            saved.ground = id.GetIndexAndSequenceNumber();
            continue;
        }
        const JPH::RVec3 at = bodies.GetPosition(id);
        const JPH::Quat turn = bodies.GetRotation(id);
        const auto motion = state.falling.contains(id.GetIndexAndSequenceNumber()) ? CollisionState::Motion::falling
                            : bodies.GetObjectLayer(id) == mover_layer          ? CollisionState::Motion::mover
                                                                                : CollisionState::Motion::still;
        saved.bodies.push_back({.id = id.GetIndexAndSequenceNumber(), .entity = entity, .shape = shapes.at(bodies.GetShape(id).GetPtr()), .motion = motion,
                                .position = {at.GetX(), at.GetY(), at.GetZ()}, .rotation = {turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW()}, .friction = bodies.GetFriction(id)});
    }
    JPH::StateRecorderImpl recorder;
    state.system.SaveState(recorder);
    saved.jolt = recorder.GetData();
    return saved;
}

void Collision::restore(const CollisionState& saved) {
    State& state = *state_;
    JPH::BodyInterface& bodies = state.system.GetBodyInterfaceNoLock();
    JPH::BodyIDVector all;
    state.system.GetBodies(all);
    std::optional<std::uint32_t> ground;
    for (const JPH::BodyID& id : all) {
        if (bodies.GetUserData(id) == ground_entity) {
            ground = id.GetIndexAndSequenceNumber();
            continue;
        }
        bodies.RemoveBody(id);
        bodies.DestroyBody(id);
    }
    if (ground != saved.ground) throw std::runtime_error("the map's ground has another body than the saved one");
    state.made.clear();
    for (const BodyShape& shape : saved.shapes) state.made.push_back(jolt_shape(shape));
    state.shapes = saved.shapes;
    state.sequences = saved.sequences;
    state.freed = saved.freed;
    state.movers = state.stills = 0;
    state.falling.clear();
    for (const CollisionState::Body& body : saved.bodies) {
        const JPH::RVec3 position(body.position[0], body.position[1], body.position[2]);
        const JPH::Quat rotation(body.rotation[0], body.rotation[1], body.rotation[2], body.rotation[3]);
        const JPH::RefConst<JPH::Shape>& shape = state.made.at(body.shape);
        JPH::BodyCreationSettings settings = body.motion == CollisionState::Motion::falling ? falling_settings(shape, state.shapes[body.shape].material, position, rotation, body.entity)
                                             : body.motion == CollisionState::Motion::mover ? JPH::BodyCreationSettings(shape, position, rotation, JPH::EMotionType::Kinematic, mover_layer)
                                                                                            : JPH::BodyCreationSettings(shape, position, rotation, JPH::EMotionType::Static, still_layer);
        settings.mUserData = body.entity;
        settings.mFriction = body.friction;
        const JPH::BodyID id(body.id);
        if (!bodies.CreateBodyWithID(id, settings)) throw std::runtime_error("Jolt refused saved body " + std::to_string(body.id));
        bodies.AddBody(id, JPH::EActivation::DontActivate);
        ++(body.motion == CollisionState::Motion::mover ? state.movers : state.stills);
        if (body.motion == CollisionState::Motion::falling) state.falling.insert(body.id);
    }
    state.touching = {saved.touching.begin(), saved.touching.end()};
    JPH::StateRecorderImpl recorder;
    recorder.WriteBytes(saved.jolt.data(), saved.jolt.size());
    recorder.Rewind();
    if (!state.system.RestoreState(recorder) || recorder.IsFailed()) throw std::runtime_error("Jolt refused the saved state of its bodies");
}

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
