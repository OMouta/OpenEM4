#pragma once
#include "content/error.hpp"
#include "game/freeplay.hpp"
#include "game/world.hpp"
#include "script/runtime.hpp"
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// OpenEM4's own saves: a header, then what Session::save writes (session.hpp says what a save
// holds). Original saves (.e4s) are not read; T09 in plan/TASKS.md records what one holds.
namespace game {
// The only version this build writes and reads.
inline constexpr std::uint32_t save_version = 7;

// Reads or writes values in one order, so that one function describes both ways. A number is its
// little-endian bytes, a float or double its bits, a string or container its count and then its
// items. Reading checks each count against the bytes left before anything is made for it, each
// enumeration against its last value and each truth value for 0 or 1, and throws content::Error
// naming the save and the offset.
class Archive {
public:
    Archive() = default;  // Writes.
    Archive(std::string_view bytes, std::string name) : reading_(true), in_(bytes), name_(std::move(name)) {}
    bool reading() const { return reading_; }
    void bytes(void* data, std::size_t size);
    // A count of items that take at least min_size bytes each: written, or read and checked.
    std::size_t count(std::size_t value, std::size_t min_size);
    [[noreturn]] void fail(const std::string& what) const;
    // Fails unless reading has used every byte.
    void finish() const;
    // The bytes left to read.
    std::size_t left() const;
    std::string take() { return std::move(out_); }
    // The entity identifiers read, in order, for checking against the registry read.
    std::vector<Entity> entities;

private:
    bool reading_ = false;
    std::string out_;
    std::string_view in_;
    std::size_t at_ = 0;
    std::string name_;
};

// The last value of an enumeration a save holds; reading takes none beyond it.
template <typename E>
struct EnumLast;

template <typename T>
    requires std::is_arithmetic_v<T>
void io(Archive& a, T& value) {
    static_assert(std::endian::native == std::endian::little, "saves hold little-endian numbers");
    if constexpr (std::is_same_v<T, bool>) {
        std::uint8_t byte = value ? 1 : 0;
        a.bytes(&byte, 1);
        if (byte > 1) a.fail("a truth value of " + std::to_string(byte));
        value = byte == 1;
    } else {
        a.bytes(&value, sizeof value);
    }
}

template <typename E>
    requires std::is_enum_v<E>
void io(Archive& a, E& value) {
    using U = std::underlying_type_t<E>;
    U raw = static_cast<U>(value);
    io(a, raw);
    if constexpr (!std::is_same_v<E, Entity>) {
        if (std::cmp_less(raw, 0) || std::cmp_greater(raw, static_cast<U>(EnumLast<E>::value))) a.fail("an enumeration value of " + std::to_string(raw));
    } else if (a.reading()) {
        a.entities.push_back(static_cast<Entity>(raw));
    }
    value = static_cast<E>(raw);
}

void io(Archive& a, std::string& text);
void io(Archive& a, std::chrono::nanoseconds& time);

template <typename... T>
void fields(Archive& a, T&... values) {
    (io(a, values), ...);
}

template <typename T, std::size_t n>
void io(Archive& a, std::array<T, n>& items) {
    for (T& item : items) io(a, item);
}

template <typename A, typename B>
void io(Archive& a, std::pair<A, B>& pair) {
    io(a, pair.first);
    io(a, pair.second);
}

template <typename... T>
void io(Archive& a, std::tuple<T...>& tuple) {
    std::apply([&](T&... items) { fields(a, items...); }, tuple);
}

// Sequences grow by one item read at a time, so that a count read takes no more memory than the
// items its bytes hold.
template <typename Sequence>
void io_sequence(Archive& a, Sequence& items) {
    const std::size_t count = a.count(items.size(), 1);
    if (!a.reading()) {
        for (auto& item : items) io(a, item);
        return;
    }
    items.clear();
    for (std::size_t i = 0; i < count; ++i) io(a, items.emplace_back());
}

template <typename T>
void io(Archive& a, std::vector<T>& items) {
    io_sequence(a, items);
}

template <typename T>
void io(Archive& a, std::deque<T>& items) {
    io_sequence(a, items);
}

// Keys must be written in order and each once.
template <typename K, typename V>
void io(Archive& a, std::map<K, V>& items) {
    const std::size_t count = a.count(items.size(), 1);
    if (!a.reading()) {
        for (auto& [key, value] : items) {
            K copy = key;
            io(a, copy);
            io(a, value);
        }
        return;
    }
    items.clear();
    for (std::size_t i = 0; i < count; ++i) {
        K key{};
        io(a, key);
        if (!items.empty() && !(items.rbegin()->first < key)) a.fail("keys out of order or repeated");
        io(a, items.emplace_hint(items.end(), std::move(key), V{})->second);
    }
}

template <typename T>
void io(Archive& a, std::set<T>& items) {
    const std::size_t count = a.count(items.size(), 1);
    if (!a.reading()) {
        for (T item : items) io(a, item);
        return;
    }
    items.clear();
    for (std::size_t i = 0; i < count; ++i) {
        T item{};
        io(a, item);
        if (!items.empty() && !(*items.rbegin() < item)) a.fail("items out of order or repeated");
        items.insert(items.end(), std::move(item));
    }
}

inline void io(Archive&, std::monostate&) {}

// Its alternative's index, then the alternative.
template <typename... T>
void io(Archive& a, std::variant<T...>& value) {
    auto index = static_cast<std::uint8_t>(value.index());
    io(a, index);
    if (a.reading()) {
        if (index >= sizeof...(T)) a.fail("alternative " + std::to_string(index) + " of " + std::to_string(sizeof...(T)));
        [&]<std::size_t... i>(std::index_sequence<i...>) { ((index == i ? (void)value.template emplace<i>() : void()), ...); }(std::index_sequence_for<T...>{});
    }
    std::visit([&](auto& item) { io(a, item); }, value);
}

template <typename T>
void io(Archive& a, std::optional<T>& value) {
    bool held = value.has_value();
    io(a, held);
    if (a.reading()) value.reset();
    if (!held) return;
    if (a.reading()) value.emplace();
    io(a, *value);
}

// What a shared pointer points at, by value: a save does not keep what pointers share.
template <typename T>
void io(Archive& a, std::shared_ptr<const T>& value) {
    bool held = value != nullptr;
    io(a, held);
    if (!held) {
        value.reset();
        return;
    }
    if (!a.reading()) {
        T copy = *value;
        io(a, copy);
        return;
    }
    auto made = std::make_shared<T>();
    io(a, *made);
    value = std::move(made);
}

// Each part of the world a save holds.
void io(Archive& a, Door& door);
void io(Archive& a, Route& route);
void io(Archive& a, RouteRequest& request);
void io(Archive& a, Action& action);
void io(Archive& a, Identity& identity);
void io(Archive& a, Position& position);
void io(Archive& a, Commands& commands);
void io(Archive& a, Actions& actions);
void io(Archive& a, Body& body);
void io(Archive& a, Faces& faces);
void io(Archive& a, Waiting& waiting);
void io(Archive& a, Cabin& cabin);
void io(Archive& a, Inside& inside);
void io(Archive& a, Falling& falling);
void io(Archive& a, BodySettings& settings);
void io(Archive& a, Traits& traits);
void io(Archive& a, Armed& armed);
void io(Archive& a, Flags& flags);
void io(Archive& a, Holding& holding);
void io(Archive& a, Held& held);
void io(Archive& a, Enclosing& enclosing);
void io(Archive& a, Blocking& blocking);
void io(Archive& a, Pulling& pulling);
void io(Archive& a, Pulled& pulled);
void io(Archive& a, EscapePath& escape);
void io(Archive& a, FireObject& fire);
void io(Archive& a, Fire& fire);
void io(Archive& a, FireRef& ref);
void io(Archive& a, Heat& heat);
void io(Archive& a, Hose& hose);
void io(Archive& a, PathFollow& path);
void io(Archive& a, Waggon& waggon);
void io(Archive& a, Train& train);
void io(Archive& a, Coupled& coupled);
void io(Archive& a, Emission& emission);
void io(Archive& a, OpenDoors& doors);
void io(Archive& a, UserData& data);
void io(Archive& a, OwnSpeed& speed);
void io(Archive& a, Lights& lights);
void io(Archive& a, Trigger& trigger);
void io(Archive& a, ActionEvent& event);
void io(Archive& a, Objective& objective);
void io(Archive& a, View& view);
void io(Archive& a, SceneCamera& camera);
void io(Archive& a, Level& level);
void io(Archive& a, Timer& timer);
void io(Archive& a, Saved& saved);
void io(Archive& a, World::Hit& hit);
void io(Archive& a, BodyShape& shape);
void io(Archive& a, CollisionState::Body& body);
void io(Archive& a, CollisionState& collision);
void io(Archive& a, EventKind& kind);
void io(Archive& a, Incident& incident);
void io(Archive& a, Freeplay& freeplay);
void io(Archive& a, script::Handle& handle);
void io(Archive& a, script::Object& object);
// Reading checks that what refers to a store or characters names one the image holds, and that
// names come in order, each once. Whether the classes and types exist is for Runtime::restore.
void io(Archive& a, script::Image& image);
}
namespace content {
void io(game::Archive& a, RouterBox& box);
void io(game::Archive& a, PhysicsMaterial& material);
void io(game::Archive& a, E4mEntryExit& point);
}

namespace game {
// The world as a save holds it: its saved fields (save.cpp lists which and why the others are
// not), and the entities with their components, the entity storage as EnTT keeps it so that new
// identifiers come as they would have. Reading builds them in world, a world of its own; adopt
// then moves them into the world loading the map made, which keeps what the map gives.
// Throws content::Error for what the save holds that no world can: an entity identifier naming no
// slot, a component naming an entity that is gone where the world needs it alive.
void io_world(Archive& a, World& world);
void adopt(World& live, World&& saved);
// Why the world cannot be saved now, or nothing: a callback's changes being recorded, an entity
// deleted by a callback that has not returned, a component a save does not hold.
std::optional<std::string> world_refusal(const World& world);

// The header and payload of a save file: the bytes Session::save returns, and the payload read
// back after the header's magic, version, length and digest have been checked. name is how errors
// name the save.
std::string seal(std::string_view payload);
std::string_view unseal(std::string_view bytes, std::string_view name);

// Writes a save to file through a new file beside it, read back and compared before it takes
// file's place, so that a write that fails or stops part way leaves what file held. Refuses bytes
// that are not a whole save, so that a damaged one never replaces a good one. Throws
// content::Error naming the file.
void write_save(const std::filesystem::path& file, std::string_view bytes);
// A save file's bytes, its header and digest checked. Throws content::Error naming the file.
std::string read_save(const std::filesystem::path& file);
}
