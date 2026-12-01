#include "scene/loading.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {
using Queue = scene::LoadQueue<int>;
using Work = scene::OrderedWork<int>;

// Takes every item that has arrived.
std::vector<int> take_all(Queue& queue) {
    std::vector<int> taken;
    while (auto next = queue.take(std::numeric_limits<std::size_t>::max())) taken.push_back(next->first);
    return taken;
}

// Waits, without sleeping, until a push or a claim has had to wait for room that many times.
template <typename Waiting>
void until_waited(const Waiting& waiting, std::size_t waits) {
    while (waiting.waits() < waits) std::this_thread::yield();
}
}

TEST_CASE("A frame takes queued items in order within its bytes and its time") {
    Queue queue(1000);
    const std::uint64_t world = queue.next_world();
    // Items 0 and 3 carry nothing to upload, such as a model or a placement.
    for (const auto& [item, bytes] : std::vector<std::pair<int, std::size_t>>{{0, 0}, {1, 40}, {2, 40}, {3, 0}, {4, 40}, {5, 40}, {6, 30}}) {
        REQUIRE(queue.push(world, item, bytes));
    }
    // A clock on which applying an item takes cost nanoseconds.
    std::uint64_t clock = 0, cost = 1;
    std::vector<int> uploaded;
    const auto frame = [&](std::size_t bytes, std::uint64_t nanoseconds) {
        uploaded.clear();
        return scene::upload_within(queue, scene::UploadBudget{.bytes = bytes, .nanoseconds = nanoseconds}, [&] { return clock; }, [&](int item) {
            uploaded.push_back(item);
            clock += cost;
        });
    };
    REQUIRE(frame(100, 1000) == 2);
    REQUIRE(uploaded == std::vector{0, 1, 2, 3});
    REQUIRE(frame(1000, 2) == 2);
    REQUIRE(uploaded == std::vector{4, 5});
    REQUIRE(frame(1000, 2) == 1);
    REQUIRE(uploaded == std::vector{6});
    REQUIRE(frame(1000, 2) == 0);
    REQUIRE(uploaded.empty());
    REQUIRE(queue.bytes() == 0);

    SECTION("a resource larger than the bytes is taken alone") {
        REQUIRE(queue.push(world, 7, 500));
        REQUIRE(queue.push(world, 8, 10));
        REQUIRE(frame(100, 1000) == 1);
        REQUIRE(uploaded == std::vector{7});
        REQUIRE(frame(100, 1000) == 1);
        REQUIRE(uploaded == std::vector{8});
    }
    SECTION("a resource that takes longer than the time is taken alone") {
        cost = 5;
        REQUIRE(queue.push(world, 7, 10));
        REQUIRE(queue.push(world, 8, 10));
        REQUIRE(frame(1000, 2) == 1);
        REQUIRE(uploaded == std::vector{7});
        REQUIRE(frame(1000, 2) == 1);
        REQUIRE(uploaded == std::vector{8});
    }
    SECTION("items without a size are taken once the time is up") {
        for (const auto& [item, bytes] : std::vector<std::pair<int, std::size_t>>{{7, 10}, {8, 0}, {9, 0}, {10, 10}}) REQUIRE(queue.push(world, item, bytes));
        REQUIRE(frame(1000, 1) == 1);
        REQUIRE(uploaded == std::vector{7, 8, 9});
    }
}

TEST_CASE("A loader ahead of uploading waits for room, and the queue stays within its limit") {
    Queue queue(100);
    const std::uint64_t world = queue.next_world();
    constexpr std::size_t count = 20;
    std::size_t pushed = 0;  // Catch2 checks only on the test's own thread.
    std::thread loader([&] {
        for (std::size_t i = 0; i < count; ++i) pushed += queue.push(world, static_cast<int>(i), 30) ? 1 : 0;
    });
    std::vector<int> taken;
    std::size_t most = 0;  // Checked once: how often this loop runs depends on thread timing.
    while (taken.size() < count) {
        // Until the last three, the loader fills the queue with three items and waits to add a
        // fourth, which would pass 100 bytes, once for each item taken.
        if (taken.size() + 3 < count) until_waited(queue, taken.size() + 1);
        most = std::max(most, queue.bytes());
        const auto item = queue.take(30);
        if (!item) std::this_thread::yield();
        if (item) taken.push_back(item->first);
    }
    loader.join();
    REQUIRE(most <= 100);
    REQUIRE(pushed == count);
    REQUIRE(queue.waits() == count - 3);
    REQUIRE(queue.peak_bytes() == 90);
    for (std::size_t i = 0; i < count; ++i) REQUIRE(taken[i] == static_cast<int>(i));

    SECTION("but a single item larger than the limit is queued alone") {
        REQUIRE(queue.push(world, 99, 250));
        REQUIRE(queue.bytes() == 250);
        REQUIRE(take_all(queue) == std::vector{99});
    }
}

TEST_CASE("Starting another world drops the earlier world's work and rejects what arrives later") {
    Queue queue(1000);
    const std::uint64_t first = queue.next_world();
    REQUIRE(queue.push(first, 1, 10));
    REQUIRE(queue.push(first, 2, 0));

    const std::uint64_t second = queue.next_world();
    REQUIRE(second != first);
    REQUIRE_FALSE(queue.current(first));
    REQUIRE(queue.current(second));
    REQUIRE(queue.bytes() == 0);
    REQUIRE(take_all(queue).empty());

    // A result of the first world that arrives late is never handed out.
    REQUIRE_FALSE(queue.push(first, 3, 10));
    REQUIRE(queue.push(second, 4, 10));
    REQUIRE(take_all(queue) == std::vector{4});
}

TEST_CASE("Starting another world cancels a loader waiting for room") {
    Queue queue(100);
    const std::uint64_t first = queue.next_world();
    bool first_pushes = false, last_push = true;
    std::thread loader([&] {
        first_pushes = queue.push(first, 1, 60) && queue.push(first, 2, 40);
        last_push = queue.push(first, 3, 40);  // Waits: nothing takes from the queue.
    });
    until_waited(queue, 1);
    const std::uint64_t second = queue.next_world();
    loader.join();
    REQUIRE(first_pushes);
    REQUIRE_FALSE(last_push);
    REQUIRE(queue.bytes() == 0);
    REQUIRE(queue.waits() == 0);
    REQUIRE(queue.push(second, 4, 100));
    REQUIRE(take_all(queue) == std::vector{4});
}

TEST_CASE("The consumer takes results in order, whichever worker finishes first") {
    Work work(1000);
    work.start(3);
    // Three workers claim a piece each and finish in another order.
    REQUIRE(work.claim() == 0);
    REQUIRE(work.claim() == 1);
    REQUIRE(work.claim() == 2);
    REQUIRE_FALSE(work.claim());
    work.finish(2, 20, 30);
    work.finish(0, 0, 10);
    work.finish(1, 10, 20);
    REQUIRE(work.peak_bytes() == 60);
    const auto never = [](std::size_t) -> int { throw std::logic_error("a worker holds this piece"); };
    REQUIRE(work.take(never) == 0);
    REQUIRE(work.take(never) == 10);
    REQUIRE(work.take(never) == 20);
}

TEST_CASE("The consumer does a piece no worker has claimed itself") {
    Work work(1000);
    work.start(3);
    REQUIRE(work.claim() == 0);
    work.finish(0, 0, 10);
    std::vector<std::size_t> done;
    const auto itself = [&](std::size_t piece) {
        done.push_back(piece);
        return static_cast<int>(piece) * 10;
    };
    REQUIRE(work.take(itself) == 0);
    REQUIRE(work.take(itself) == 10);
    // A worker claims the piece after it.
    REQUIRE(work.claim() == 2);
    REQUIRE(done == std::vector<std::size_t>{1});
}

TEST_CASE("Workers stop claiming while finished results hold the limit") {
    Work work(100);
    work.start(4);
    REQUIRE(work.claim() == 0);
    work.finish(0, 0, 60);
    REQUIRE(work.claim() == 1);
    work.finish(1, 10, 50);
    std::optional<std::size_t> claimed;
    std::thread worker([&] { claimed = work.claim(); });
    until_waited(work, 1);
    REQUIRE(work.take([](std::size_t) { return -1; }) == 0);
    worker.join();
    REQUIRE(claimed == 2);
    REQUIRE(work.peak_bytes() == 110);
    REQUIRE(work.waits() == 1);
}

TEST_CASE("A worker waits for the work to start, and stopping ends claiming") {
    Work work(10);
    std::optional<std::size_t> first;
    std::thread early([&] { first = work.claim(); });
    until_waited(work, 1);
    work.start(3);
    early.join();
    REQUIRE(first == 0);
    work.finish(0, 0, 10);

    std::optional<std::size_t> second = 99;
    std::thread blocked([&] { second = work.claim(); });
    until_waited(work, 2);
    work.stop();
    blocked.join();
    REQUIRE_FALSE(second);
    REQUIRE_FALSE(work.claim());
}

TEST_CASE("The consumer waits for a piece a worker holds") {
    Work work(1000);
    work.start(1);
    REQUIRE(work.claim() == 0);
    int taken = -1;
    std::thread consumer([&] { taken = work.take([](std::size_t) { return -1; }); });
    work.finish(0, 7, 1);
    consumer.join();
    REQUIRE(taken == 7);
}
