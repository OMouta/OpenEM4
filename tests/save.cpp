#include "content/e4m.hpp"
#include "content/error.hpp"
#include "game/save.hpp"
#include "game/session.hpp"
#include "heap.hpp"
#include "jobs/scheduler.hpp"
#include "resume.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// An empty content root in the temporary directory.
struct Root {
    std::filesystem::path path;
    explicit Root(std::string_view name) : path(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~Root() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// A flat map at z -782 with a person, a vehicle and a crate.
content::E4mMap lot() {
    content::E4mMap map{};
    map.height_columns = 3;
    map.height_rows = 3;
    map.heights.assign(9, 20000);
    const auto place = [&](std::uint32_t type, std::uint32_t id, std::string name, std::array<float, 3> position) {
        content::E4mObject object{};
        object.type = type;
        object.id = id;
        object.name = std::move(name);
        object.prototype = "mod:Prototypes/" + object.name + ".e4p";
        object.position = position;
        map.objects.push_back(std::move(object));
    };
    place(16, 101, "walker", {0, 0, -782});
    place(8, 102, "van", {500, 500, -782});
    place(2, 103, "crate", {-200, 0, -782});
    return map;
}

game::Action wait(std::int64_t ms) { return {.type = game::Action::Type::wait, .remaining_ms = ms}; }

// The walker on its way to (1000, 0) with two waits queued behind the move, the van driving and
// a move ordered for later; run to 1250 ms.
void set_off(game::Session& session) {
    session.move("walker", 1000, 0, 0);
    session.move("van", -500, 500, 0);
    session.move("walker", -300, 0, 6000);
    session.run_until(0);
    game::World& world = session.world();
    game::push(world, session.find_object("walker"), game::Insert::append, wait(1500));
    game::push(world, session.find_object("walker"), game::Insert::append, wait(500));
    session.run_until(1250);
}

std::string_view text(std::span<const std::byte> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
std::span<const std::byte> bytes(std::string_view text) { return std::as_bytes(std::span(text.data(), text.size())); }

struct Unsaved {
    int value = 0;
};
}

TEST_CASE("A session saved mid-move resumes as if it had not stopped, serial and with workers") {
    const Root root("openem4-save-moves");
    for (const std::size_t workers : {std::size_t{0}, std::size_t{4}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        game::Session session({root.path}, lot(), "lot", &scheduler);
        set_off(session);
        REQUIRE(session.capture().find("  action 3 wait 1500\n") != std::string::npos);
        check_resume(session, {root.path}, lot(), "lot", 4000, &scheduler);
        // Again with what is left: the walker waiting, the later order pending.
        check_resume(session, {root.path}, lot(), "lot", 20000, &scheduler);
        CHECK(session.world().registry.get<game::Position>(session.find_object("walker")).value == game::Vec3{-300, 0, -782});
    }
}

// Scripts hold objects by identifier, which the capture does not show.
TEST_CASE("A resumed world gives new objects the identifiers the uninterrupted one gives") {
    const Root root("openem4-save-identifiers");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    game::remove_object(session.world(), session.find_object("crate"));
    game::remove_object(session.world(), session.find_object("van"));
    const std::string save = session.save();
    const std::unique_ptr<game::Session> resumed = game::Session::resume({root.path}, lot(), "lot", save, "identifiers");
    for (game::Session* run : {&session, resumed.get()}) {
        std::vector<game::Entity> made;
        for (int i = 0; i < 3; ++i) made.push_back(game::spawn(run->world(), {.kind = game::Kind::object, .name = "box"}, {0, 0, -782}, {}));
        CHECK(made == std::vector{game::Entity{0x1'00000002}, game::Entity{0x1'00000003}, game::Entity{4}});
    }
    CHECK(resumed->capture() == session.capture());
}

TEST_CASE("A save names the map it was made on, its version and its digest") {
    const Root root("openem4-save-header");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    const std::string save = session.save();
    CHECK(game::Session::saved_map(save, "a") == "lot");
    CHECK_THROWS_WITH(game::Session::resume({root.path}, lot(), "other", save, "a"), "save a was made on lot, not other");
    CHECK_THROWS_WITH(game::Session::check_save("OPENEM4", "a"), "save a: not an OpenEM4 save");
    std::string later = save;
    later[8] = 2;
    CHECK_THROWS_WITH(game::Session::check_save(later, "a"), "save a: version 2, which this build does not read; it reads version 1");
    std::string damaged = save;
    damaged[damaged.size() / 2] ^= 1;
    CHECK_THROWS_WITH(game::Session::check_save(damaged, "a"), "save a: its bytes do not match its digest: it is damaged");
    std::string longer = save + "x";
    CHECK_THROWS_AS(game::Session::check_save(longer, "a"), content::Error);
}

TEST_CASE("A save refuses while a callback's changes are recorded and for a component it does not hold") {
    const Root root("openem4-save-refusals");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    game::World& world = session.world();
    world.journal.emplace();
    CHECK_THROWS_WITH(session.save(), "the session cannot be saved now: a callback's changes are being recorded");
    world.journal.reset();
    // A component added to the world must be saved: one that is not makes saving refuse, so that a
    // test catches it.
    world.registry.emplace<Unsaved>(session.find_object("crate"));
    CHECK_THROWS_WITH(session.save(), Catch::Matchers::StartsWith("the session cannot be saved now: a component a save does not hold, "));
    world.registry.remove<Unsaved>(session.find_object("crate"));
    CHECK_NOTHROW(session.save());
}

TEST_CASE("Reading a save fails cleanly on every truncation and changed byte") {
    const Root root("openem4-save-sweep");
    game::Session session({root.path}, lot(), "lot");
    set_off(session);
    const std::string save = session.save();
    const auto check = [](std::span<const std::byte> data) { game::Session::check_save(text(data), "swept"); };
    // Reading makes a session's state, most of what a read holds.
    const std::size_t valid = peak_heap([&] { check(bytes(save)); });
    // The header is checked first, and the digest catches a changed byte in the rest.
    CHECK(sweep(bytes(save), valid + heap_for(bytes(save), 4), check) == "");
    // Signed again after each change, so the reader's own checks see every change. A changed byte
    // can give an entity a kind of component no other has, whose storage takes a page of 4096
    // identifiers and one of 1024 components, the cabin the largest.
    const std::size_t page = 4096 * sizeof(game::Entity) + 1024 * sizeof(game::Cabin);
    const std::string payload = save.substr(28);
    CHECK(sweep(bytes(payload), valid + page + heap_for(bytes(save), 8), [](std::span<const std::byte> data) { game::Session::check_save(game::seal(text(data)), "swept"); }) == "");
}

