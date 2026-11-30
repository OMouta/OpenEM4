#pragma once
#include "content/error.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include <vector>

// The test program counts its heap (heap.cpp replaces operator new), so that a test can bound
// what a reader holds at once for an input.
extern std::atomic<std::ptrdiff_t> heap_in_use, heap_peak;

// The most heap a call holds at once beyond what was in use before it.
template <typename Call>
std::size_t peak_heap(Call&& call) {
    const std::ptrdiff_t before = heap_in_use;
    heap_peak = before;
    call();
    return static_cast<std::size_t>(heap_peak - before);
}

// Feeds read every prefix of input, then input with each byte changed in turn to six other values.
// read must return or throw content::Error, holding at most heap_limit bytes of heap at once.
// Returns how the first input that broke this did so, or nothing.
template <typename Read>
std::string sweep(std::span<const std::byte> input, std::size_t heap_limit, Read read) {
    std::vector<std::byte> data;
    const auto feed = [&](const std::string& what) -> std::string {
        try {
            const std::size_t peak = peak_heap([&] {
                try {
                    read(std::span<const std::byte>(data));
                } catch (const content::Error&) {
                }
            });
            if (peak > heap_limit) return what + " held " + std::to_string(peak) + " bytes of heap";
        } catch (const std::exception& error) {
            return what + " threw " + error.what();
        }
        return {};
    };
    for (std::size_t size = 0; size < input.size(); ++size) {
        data.assign(input.begin(), input.begin() + static_cast<std::ptrdiff_t>(size));
        if (std::string failure = feed("the first " + std::to_string(size) + " bytes"); !failure.empty()) return failure;
    }
    for (std::size_t at = 0; at < input.size(); ++at) {
        const auto original = std::to_integer<std::uint8_t>(input[at]);
        for (const int value : {original + 1, original - 1, 0x00, 0x7F, 0x80, 0xFF}) {
            if (static_cast<std::uint8_t>(value) == original) continue;
            data.assign(input.begin(), input.end());
            data[at] = static_cast<std::byte>(value);
            if (std::string failure = feed("byte " + std::to_string(at) + " set to " + std::to_string(value & 0xFF)); !failure.empty()) return failure;
        }
    }
    return {};
}

// Room for the heap a reader may hold for an input: per_byte for each byte, and a little more.
inline std::size_t heap_for(std::span<const std::byte> input, std::size_t per_byte) { return 4096 + per_byte * input.size(); }
