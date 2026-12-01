#include "jobs/scheduler.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
// Holds the jobs that pass it until the test opens it, and tells the test how many have arrived.
class Gate {
public:
    void pass() {
        std::unique_lock lock(mutex_);
        ++arrived_;
        changed_.notify_all();
        changed_.wait(lock, [&] { return open_; });
    }
    void open() {
        {
            const std::lock_guard lock(mutex_);
            open_ = true;
        }
        changed_.notify_all();
    }
    void until_arrived(std::size_t count) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return arrived_ >= count; });
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::size_t arrived_ = 0;
    bool open_ = false;
};

// Jobs log what they did; the test reads the log once the jobs it waited for have ended.
class Log {
public:
    void add(std::string entry) {
        const std::lock_guard lock(mutex_);
        entries_.push_back(std::move(entry));
    }
    std::vector<std::string> entries() {
        const std::lock_guard lock(mutex_);
        return entries_;
    }

private:
    std::mutex mutex_;
    std::vector<std::string> entries_;
};
}

TEST_CASE("A full queue holds back whoever submits until a worker starts a job") {
    jobs::Scheduler scheduler(1, 2);
    Gate gate;
    Log log;
    const jobs::Job first = scheduler.submit([&] {
        gate.pass();
        log.add("first");
    });
    gate.until_arrived(1);
    REQUIRE(scheduler.queued() == 0);
    scheduler.submit([&] { log.add("second"); });
    scheduler.submit([&] { log.add("third"); });
    REQUIRE(scheduler.queued() == 2);

    jobs::Job fourth;
    std::thread submitter([&] { fourth = scheduler.submit([&] { log.add("fourth"); }); });
    while (scheduler.waits() < 1) std::this_thread::yield();
    REQUIRE(scheduler.queued() == 2);
    gate.open();
    submitter.join();
    scheduler.wait(fourth);
    REQUIRE(log.entries() == std::vector<std::string>{"first", "second", "third", "fourth"});
    REQUIRE(scheduler.waits() == 1);
    REQUIRE(scheduler.queued() == 0);
}

TEST_CASE("A job runs after the jobs it names, and ends as one of them did if it failed or was cancelled") {
    jobs::Scheduler scheduler(3);
    Log log;
    Gate a_gate, b_gate;
    const jobs::Job a = scheduler.submit([&] {
        a_gate.pass();
        log.add("a");
    });
    const jobs::Job b = scheduler.submit([&] {
        b_gate.pass();
        log.add("b");
    });
    const jobs::Job c = scheduler.submit([&] { log.add("c after a and b"); }, {a, b});
    const jobs::Job d = scheduler.submit([&] { log.add("d"); });
    scheduler.wait(d);
    b_gate.open();
    scheduler.wait(b);
    REQUIRE(scheduler.queued() == 1);  // c, which still waits for a.
    a_gate.open();
    scheduler.wait(c);
    REQUIRE(log.entries() == std::vector<std::string>{"d", "b", "a", "c after a and b"});

    bool ran = false;
    const jobs::Job broken = scheduler.submit([] { throw std::runtime_error("no road"); });
    const jobs::Job after_broken = scheduler.submit([&] { ran = true; }, {broken});
    REQUIRE_THROWS_WITH(scheduler.wait(after_broken), "no road");

    // With every worker held, a job stays queued, and cancelling it cancels what runs after it.
    Gate hold;
    std::vector<jobs::Job> held;
    for (int i = 0; i < 3; ++i) held.push_back(scheduler.submit([&] { hold.pass(); }));
    hold.until_arrived(3);
    const jobs::Job queued = scheduler.submit([&] { ran = true; });
    const jobs::Job after_queued = scheduler.submit([&] { ran = true; }, {queued});
    const jobs::Job after_both = scheduler.submit([&] { ran = true; }, {held[0], after_queued});
    REQUIRE(scheduler.cancel(queued));
    REQUIRE_FALSE(scheduler.cancel(queued));
    REQUIRE(scheduler.queued() == 0);
    hold.open();
    REQUIRE_THROWS_AS(scheduler.wait(after_queued), jobs::Cancelled);
    REQUIRE_THROWS_AS(scheduler.wait(after_both), jobs::Cancelled);
    for (const jobs::Job& job : held) scheduler.wait(job);
    REQUIRE_FALSE(ran);
}

namespace {
// A binary tree of jobs, each computing its value from its parent's, waited for leaf by leaf.
std::vector<std::uint64_t> tree(jobs::Scheduler& scheduler) {
    constexpr std::size_t count = 255;
    std::vector<std::uint64_t> values(count);
    std::vector<jobs::Job> made;
    for (std::size_t i = 0; i < count; ++i) {
        std::vector<jobs::Job> after;
        if (i > 0) after.push_back(made[(i - 1) / 2]);
        made.push_back(scheduler.submit([&values, i] { values[i] = i == 0 ? 1 : values[(i - 1) / 2] * 31 + i; }, std::move(after)));
    }
    for (std::size_t i = count; i-- > 0;) scheduler.wait(made[i]);
    return values;
}
}

TEST_CASE("Serial mode runs each job on the submitting thread before submit returns, with the results of workers") {
    jobs::Scheduler serial(0);
    REQUIRE(serial.workers() == 0);
    std::thread::id ran_on;
    serial.submit([&] { ran_on = std::this_thread::get_id(); });
    REQUIRE(ran_on == std::this_thread::get_id());
    REQUIRE(serial.queued() == 0);

    const std::vector<std::uint64_t> reference = tree(serial);
    REQUIRE(reference[254] == 29'473'283'145);
    for (const std::size_t workers : {std::size_t{1}, std::size_t{2}, std::size_t{8}}) {
        jobs::Scheduler scheduler(workers, 16);
        CHECK(tree(scheduler) == reference);
    }
}

TEST_CASE("A job that throws reports its error to whoever waits for it, and the scheduler carries on") {
    for (const std::size_t workers : {std::size_t{0}, std::size_t{2}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        const jobs::Job job = scheduler.submit([] { throw std::runtime_error("route failed"); });
        REQUIRE_THROWS_WITH(scheduler.wait(job), "route failed");
        REQUIRE_THROWS_WITH(scheduler.wait(job), "route failed");
        int value = 0;
        scheduler.wait(scheduler.submit([&] { value = 7; }));
        REQUIRE(value == 7);
    }
}

TEST_CASE("Shutting down cancels queued jobs, lets the running one finish and joins the workers") {
    jobs::Scheduler scheduler(1);
    Gate gate;
    bool first_done = false, later_ran = false;
    const jobs::Job first = scheduler.submit([&] {
        gate.pass();
        first_done = true;
    });
    gate.until_arrived(1);
    const jobs::Job second = scheduler.submit([&] { later_ran = true; });
    const jobs::Job third = scheduler.submit([&] { later_ran = true; }, {second});
    const jobs::Job fourth = scheduler.submit([&] { later_ran = true; }, {first});
    REQUIRE(scheduler.queued() == 3);
    // Shutting down cancels the second and third at once; the fourth waits for the first, which
    // the opener lets finish once they are cancelled.
    std::thread opener([&] {
        while (scheduler.queued() > 1) std::this_thread::yield();
        gate.open();
    });
    scheduler.shutdown();
    opener.join();
    REQUIRE(first_done);
    REQUIRE_FALSE(later_ran);
    REQUIRE_NOTHROW(scheduler.wait(first));
    REQUIRE_THROWS_AS(scheduler.wait(second), jobs::Cancelled);
    REQUIRE_THROWS_AS(scheduler.wait(third), jobs::Cancelled);
    REQUIRE_THROWS_AS(scheduler.wait(fourth), jobs::Cancelled);
    REQUIRE(scheduler.queued() == 0);
    REQUIRE_THROWS_AS(scheduler.submit([] {}), std::logic_error);
}

// A world's owner cancels the jobs it requested under that world's generation when it unloads.
TEST_CASE("Cancelling an unloaded world's jobs never waits, leaves its running job to finish and the next world's jobs to run") {
    jobs::Scheduler scheduler(1);
    Gate gate;
    Log log;
    std::vector<jobs::Job> old_world{scheduler.submit([&] {
        gate.pass();
        log.add("old running");
    })};
    gate.until_arrived(1);
    old_world.push_back(scheduler.submit([&] { log.add("old queued"); }));
    old_world.push_back(scheduler.submit([&] { log.add("old queued"); }));
    const jobs::Job next_world = scheduler.submit([&] { log.add("next"); });
    std::size_t cancelled = 0;
    for (const jobs::Job& job : old_world) cancelled += scheduler.cancel(job) ? 1 : 0;
    REQUIRE(cancelled == 2);
    gate.open();
    scheduler.wait(next_world);
    REQUIRE(log.entries() == std::vector<std::string>{"old running", "next"});
    REQUIRE_NOTHROW(scheduler.wait(old_world[0]));
    REQUIRE_THROWS_AS(scheduler.wait(old_world[1]), jobs::Cancelled);
}

TEST_CASE("Parallel work calls each index once and returns after the last call") {
    for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{4}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        std::vector<int> calls(1000);
        jobs::parallel_for(scheduler, calls.size(), [&](std::size_t i) { calls[i] += static_cast<int>(i % 7) + 1; });
        for (std::size_t i = 0; i < calls.size(); ++i) REQUIRE(calls[i] == static_cast<int>(i % 7) + 1);
        jobs::parallel_for(scheduler, 0, [](std::size_t) { FAIL("no index to call"); });
        REQUIRE(scheduler.queued() == 0);
    }
}

TEST_CASE("Parallel work finishes on the calling thread while every worker is busy, and cancels its queued helpers") {
    jobs::Scheduler scheduler(2);
    Gate gate;
    std::vector<jobs::Job> held;
    for (int i = 0; i < 2; ++i) held.push_back(scheduler.submit([&] { gate.pass(); }));
    gate.until_arrived(2);
    std::vector<std::thread::id> ran_on(50);
    jobs::parallel_for(scheduler, ran_on.size(), [&](std::size_t i) { ran_on[i] = std::this_thread::get_id(); });
    REQUIRE(std::ranges::all_of(ran_on, [](std::thread::id id) { return id == std::this_thread::get_id(); }));
    REQUIRE(scheduler.queued() == 0);
    gate.open();
    for (const jobs::Job& job : held) scheduler.wait(job);
}

TEST_CASE("Parallel work rethrows the first exception once every started call has returned") {
    for (const std::size_t workers : {std::size_t{0}, std::size_t{3}}) {
        INFO(workers << " workers");
        jobs::Scheduler scheduler(workers);
        REQUIRE_THROWS_WITH(jobs::parallel_for(scheduler, 100,
                                               [](std::size_t i) {
                                                   if (i == 40) throw std::runtime_error("no pose");
                                               }),
                            "no pose");
        int value = 0;
        scheduler.wait(scheduler.submit([&] { value = 7; }));
        REQUIRE(value == 7);
    }
}

// Run with "[bench]". Prints what a job costs from submit to the end of a wait.
TEST_CASE("Job overhead", "[.][bench]") {
    using clock = std::chrono::steady_clock;
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    for (const std::size_t workers : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{cores}}) {
        jobs::Scheduler scheduler(workers);
        // Throughput: many empty jobs, waited for at the end.
        constexpr std::size_t many = 200'000;
        std::vector<jobs::Job> made;
        made.reserve(many);
        const clock::time_point start = clock::now();
        for (std::size_t i = 0; i < many; ++i) made.push_back(scheduler.submit([] {}));
        for (const jobs::Job& job : made) scheduler.wait(job);
        const double each = std::chrono::duration<double, std::nano>(clock::now() - start).count() / many;
        // Latency: one empty job submitted and waited for at a time.
        constexpr std::size_t trips = 20'000;
        const clock::time_point trip_start = clock::now();
        for (std::size_t i = 0; i < trips; ++i) scheduler.wait(scheduler.submit([] {}));
        const double trip = std::chrono::duration<double, std::nano>(clock::now() - trip_start).count() / trips;
        std::printf("jobs: %zu workers: %.0f ns a job in a batch of %zu, %.0f ns a job submitted and waited for alone, %zu submits waited for room\n", workers, each,
                    many, trip, scheduler.waits());
    }
}
