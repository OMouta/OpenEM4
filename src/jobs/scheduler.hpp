#pragma once
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

// Independent work on a fixed set of worker threads. A job is a function that runs once, after
// the jobs it names have finished. Whoever holds a job waits for it or cancels it. Nothing here
// tells anyone whether a job has finished without waiting for it, so that the simulation cannot
// come to depend on thread timing. Two rules for consuming results (T07 in plan/TASKS.md):
// - Work the simulation can observe is applied at a tick boundary fixed when it is requested,
//   and the simulation waits there until it has finished.
// - Work only presentation uses may stream through a queue of its own and be taken as it arrives.
namespace jobs {
// What Scheduler::wait throws for a job cancelled before it ran.
struct Cancelled : std::runtime_error {
    Cancelled() : std::runtime_error("the job was cancelled before it ran") {}
};

struct Record;
using Job = std::shared_ptr<Record>;
enum class State : unsigned char;

class Scheduler {
public:
    // Starts workers threads. With none, the scheduler is serial: each job runs on the thread that
    // submits it, before submit returns, so a run in serial mode is the reference for runs with
    // threads. A job that waits for its consumer, such as the viewer's load, which waits for frames
    // to take what it decoded, needs a worker: in serial mode it would wait on its own thread.
    // At most capacity jobs wait to start; submit waits for room beyond that.
    explicit Scheduler(std::size_t workers, std::size_t capacity = 1024);
    // Shuts down.
    ~Scheduler();
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // Queues work to run once every job in after has finished. If one of those failed or was
    // cancelled, the job ends the same way without running. Waits while capacity jobs are queued.
    // Jobs must not submit or wait for jobs: a worker waiting for room or for another job could
    // wait for itself.
    Job submit(std::function<void()> work, std::vector<Job> after = {});
    // Waits until the job has run, then rethrows what it threw, if anything. Throws Cancelled if it
    // was cancelled before it ran.
    void wait(const Job& job);
    // Cancels a job that has not started, and the jobs that wait for it; returns whether it did.
    // A running job runs to its end. Never waits for a job.
    bool cancel(const Job& job);
    // Cancels every queued job, lets the running ones finish and joins the workers, so no job is
    // left half run. Submitting afterwards throws std::logic_error.
    void shutdown();

    std::size_t workers() const;
    // Jobs submitted that have not started, and how many submits have had to wait for room.
    std::size_t queued() const;
    std::size_t waits() const;

private:
    void work();
    void end(Record& job, State state, std::exception_ptr error);

    mutable std::mutex mutex_;
    std::condition_variable ready_, ended_, room_;
    std::deque<Job> ready_jobs_;  // In submit order. Cancelled jobs stay until a worker skips them.
    std::size_t queued_ = 0, waits_ = 0;
    std::size_t capacity_;
    bool stopping_ = false;
    std::vector<std::thread> threads_;
};

// Calls work(i) once for each i below count, on the calling thread and on whichever of the
// scheduler's workers are free, and returns once every call has returned, rethrowing the first
// exception one threw. The calling thread takes indices until none is left and then cancels the
// helpers that have not started, so the work finishes even while every worker is busy with other
// jobs, such as a scene's load. Not for use inside a job, which must not submit or wait.
void parallel_for(Scheduler& scheduler, std::size_t count, const std::function<void(std::size_t)>& work);
}
