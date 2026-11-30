#include "content/files.hpp"
#include "triangle.hpp"
#include "viewer.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
constexpr const char* usage =
    "Usage:\n"
    "  openem4                         show the authored test triangle\n"
    "  openem4 --smoke-test            verify the triangle offscreen and exit\n"
    "  openem4 (--prototype <logical> | --map <logical>) --root <dir> [--root <dir>...]\n"
    "          [--capture <file.png>] [--size <width> <height>] [--yaw <degrees>] [--pitch <degrees>]\n"
    "          [--target <x> <y> <z>] [--distance <units>] [--time <seconds>] [--animation <name>]\n"
    "          [--lights <name>[,<name>...]]\n"
    "          [--switch-after <uploads> (--prototype <logical> | --map <logical>) --root <dir>...]...\n"
    "      Show a prototype such as mod:Prototypes/Vehicles/Ambulance/itw.e4p, or a map such as\n"
    "      mod:Maps/m01.e4m with its terrain and objects. Roots are searched in the order given: a\n"
    "      mod directory first, then the game's Data directory.\n"
    "      Animations start --time seconds in, 0 by default, and run on in the window. Each object\n"
    "      plays its default animation, or the one --animation names.\n"
    "      Fixed lights show by day. --lights switches on more, as the game's scripts and clock\n"
    "      would: night, rear, blue, head, special, green, yellow, red, left, right, or all.\n"
    "      In the window: left drag orbits, right or middle drag slides the view over the ground,\n"
    "      the wheel zooms, and WASD or the arrow keys move. Hold Shift to move faster.\n"
    "      Objects appear as they load. --switch-after loads another scene in place of the one\n"
    "      loading once that has uploaded the given number of textures and buffers or finished, as\n"
    "      a profile switch would. It may repeat.\n"
    "      With --capture, write one frame of the last scene, once it has loaded, to a PNG and exit.\n"
    "  openem4 --resolve <logical> --root <dir> [--root <dir>...]\n"
    "      Print where a logical name is looked for, in order, and which file is selected.";

// Prints each candidate as selected, found or missing. Returns 1 if none exists.
int print_lookup(const std::vector<std::string_view>& args) {
    std::vector<std::filesystem::path> roots;
    for (std::size_t i = 2; i + 1 < args.size() && args[i] == "--root"; i += 2) roots.emplace_back(std::string(args[i + 1]));
    if (roots.empty() || args.size() != 2 + 2 * roots.size()) throw std::runtime_error(usage);
    const content::Lookup lookup = content::trace_logical(roots, args[1]);
    for (const content::Candidate& candidate : lookup.candidates) {
        const char* state = candidate.file == lookup.selected ? "selected" : candidate.exists ? "found" : "missing";
        std::printf("%-8s %s\n", state, candidate.file.generic_string().c_str());
    }
    return lookup.selected.empty() ? 1 : 0;
}

scene::LightSwitches parse_lights(std::string_view list) {
    // In the order of content::LightType.
    constexpr std::string_view types[]{"fixed", "rear", "blue", "head", "special", "green", "yellow", "red", "left", "right"};
    scene::LightSwitches lights;
    for (std::size_t start = 0; start <= list.size();) {
        const std::size_t comma = std::min(list.find(',', start), list.size());
        const std::string_view name = list.substr(start, comma - start);
        start = comma + 1;
        if (name == "night" || name == "all") {
            lights.night = true;
            if (name == "all") lights.types = ~0u;
            continue;
        }
        const auto found = std::ranges::find(types, name);
        if (found == std::begin(types) || found == std::end(types)) throw std::runtime_error("Unknown light " + std::string(name) + "\n" + usage);
        lights.types |= 1u << (found - std::begin(types));
    }
    return lights;
}

ViewerOptions parse_viewer_options(const std::vector<std::string_view>& args) {
    ViewerOptions options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view name = args[i];
        const auto text = [&]() -> std::string {
            if (++i >= args.size()) throw std::runtime_error(std::string(name) + " needs a value\n" + usage);
            return std::string(args[i]);
        };
        const auto number = [&] { return static_cast<float>(std::atof(text().c_str())); };
        SceneSource& scene = options.switches.empty() ? options.scene : options.switches.back().second;
        if (name == "--prototype") {
            scene.prototype = text();
        } else if (name == "--map") {
            scene.map = text();
        } else if (name == "--root") {
            scene.roots.emplace_back(text());
        } else if (name == "--switch-after") {
            options.switches.push_back({static_cast<std::size_t>(std::atoll(text().c_str())), {}});
        } else if (name == "--capture") {
            options.capture = text();
        } else if (name == "--size") {
            options.width = static_cast<std::uint32_t>(std::atoi(text().c_str()));
            options.height = static_cast<std::uint32_t>(std::atoi(text().c_str()));
        } else if (name == "--yaw") {
            options.yaw = number();
        } else if (name == "--pitch") {
            options.pitch = number();
        } else if (name == "--target") {
            scene::Vec3 target;
            for (float& axis : target) axis = number();
            options.target = target;
        } else if (name == "--distance") {
            options.distance = number();
        } else if (name == "--time") {
            options.time = number();
        } else if (name == "--animation") {
            options.animation = text();
        } else if (name == "--lights") {
            options.lights = parse_lights(text());
        } else {
            throw std::runtime_error("Unknown argument " + std::string(name) + "\n" + usage);
        }
    }
    const auto complete = [](const SceneSource& scene) { return scene.prototype.empty() != scene.map.empty() && !scene.roots.empty(); };
    const bool sane_size = options.width >= 16 && options.width <= 8192 && options.height >= 16 && options.height <= 8192;
    if (!complete(options.scene) || !std::ranges::all_of(options.switches, complete, &std::pair<std::size_t, SceneSource>::second) || !sane_size) {
        throw std::runtime_error(usage);
    }
    return options;
}
}

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> args(argv + 1, argv + argc);
        if (args.empty()) {
            triangle::show();
        } else if (args.size() == 1 && args[0] == "--smoke-test") {
            triangle::smoke_test();
        } else if (args.size() >= 2 && args[0] == "--resolve") {
            return print_lookup(args);
        } else {
            view_scene(parse_viewer_options(args));
        }
        return 0;
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
        return 1;
    }
}
