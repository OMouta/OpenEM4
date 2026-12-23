#include "content/e4m.hpp"
#include "content/files.hpp"
#include "game/session.hpp"
#include "game/world.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

// Needs a lawful installation (OPENEM4_GAME_DATA). Four vehicles and their seven crew are sent to
// the same points of mission 01's narrow street, get out and in there and drive off at once.
TEST_CASE("Installed mission 01's vehicles and crews crowded onto one point never stand in or go through each other") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::vector<std::filesystem::path> roots{data_directory};
    game::Session session(roots, content::read_e4m(content::read_file(content::find_logical(roots, "mod:Maps/m01.e4m"))), "mod:Maps/m01.e4m");
    session.load_commands();
    session.load_mission("mod:Scripts/Game/Mission/1.script");
    session.call("RW", -780, 1080, 0);
    for (int i = 0; i < 3; ++i) session.call("RTW", -780, 1080, 0);
    const std::vector<std::string> cars{"#96308", "#96310", "#96313", "#96316"}, crew{"#96309", "#96311", "#96312", "#96314", "#96315", "#96317", "#96318"};
    for (const std::string& car : cars) session.issue("EmptyCar", car, car, 30000);
    for (const std::string& person : crew) session.issue("MoveTo", person, -500, 700, 34000);
    for (const std::string& person : crew) session.issue("MoveTo", person, -780, 1500, 42000);
    for (const std::string& car : cars) session.issue("MoveTo", car, -500, 700, 42000);
    for (const std::string& person : crew) session.issue("MoveTo", person, -780, 1080, 52000);
    for (const std::string& car : cars) session.issue("MoveTo", car, -1500, 1080, 54000);
    session.issue("EnterCar", crew[0], cars[0], 62000);
    for (std::size_t i = 0; i < 6; ++i) session.issue("EnterCar", crew[i + 1], cars[1 + i / 2], 62000);
    for (const std::string& car : cars) session.issue("GoHome", car, car, 80000);

    const game::World& world = session.world();
    while (world.now_ms < 100000) {
        session.run_until(world.now_ms + world.step_ms);
        std::vector<game::Entity> units;
        for (const game::Entity entity : world.spawned) {
            if (world.registry.all_of<game::Body, game::Selectable>(entity) && !world.registry.any_of<game::Inside, game::Held, game::Hidden>(entity)) units.push_back(entity);
        }
        for (std::size_t i = 0; i < units.size(); ++i) {
            for (std::size_t j = i + 1; j < units.size(); ++j) {
                const auto team = [&](game::Entity entity) { return !world.collision->shape_of(world.registry.get<game::Body>(entity).shape).boxes.empty() && world.registry.get<game::Identity>(entity).kind == game::Kind::person; };
                // A stretcher team turns where it stands, to load at a vehicle's rear among others.
                if (team(units[i]) || team(units[j])) continue;
                const double deep = game::overlap(world, units[i], units[j]);
                // Persons brush past each other where there is no other way.
                if (deep <= game::person_squeeze + 1) continue;
                INFO(world.now_ms << " " << game::label(world, units[i]) << " stands " << deep << " deep in " << game::label(world, units[j]));
                CHECK(false);
            }
        }
    }
    for (const std::string& line : world.trace) {
        if (line.find(" pass #963") == std::string::npos) continue;
        INFO(line);
        CHECK(false);
    }
    CHECK_FALSE(session.failed());
}
