#pragma once
#include "game/session.hpp"
#include "jobs/scheduler.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The first line where two captures differ, both sides, or nothing if they are the same.
inline std::string first_difference(std::string_view expected, std::string_view actual) {
    for (std::size_t line = 1, start = 0;; ++line) {
        const std::size_t a = std::min(expected.find('\n', start), expected.size()), b = std::min(actual.find('\n', start), actual.size());
        const std::string_view x = expected.substr(start, a - start), y = actual.substr(start, b - start);
        if (x != y) return "line " + std::to_string(line) + ": expected '" + std::string(x) + "', got '" + std::string(y) + "'";
        if (a == expected.size() || b == actual.size()) return a == expected.size() && b == actual.size() ? "" : "one capture ends at line " + std::to_string(line);
        start = a + 1;
    }
}

// Saves a session where it stands and resumes the save in a new session on the same map, which
// must start where the saved one stands; runs both to end_ms, and they must reach the same capture
// with the same trace from the save on. Returns the save.
inline std::string check_resume(game::Session& session, const std::vector<std::filesystem::path>& roots, const content::E4mMap& map, std::string_view map_name,
                                std::int64_t end_ms, jobs::Scheduler* jobs = nullptr) {
    const std::string bytes = session.save();
    const std::string saved = session.capture();
    const std::size_t saved_lines = session.world().trace.size();
    const std::unique_ptr<game::Session> resumed = game::Session::resume(roots, map, map_name, bytes, "resume test", jobs);
    CHECK(first_difference(saved, resumed->capture()) == "");
    CHECK(resumed->world().trace.empty());
    session.run_until(end_ms);
    resumed->run_until(end_ms);
    const std::vector<std::string> expected(session.world().trace.begin() + static_cast<std::ptrdiff_t>(saved_lines), session.world().trace.end());
    CHECK(resumed->world().trace == expected);
    CHECK(first_difference(session.capture(), resumed->capture()) == "");
    CHECK(resumed->executed() == session.executed());
    return bytes;
}
