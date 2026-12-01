#include "jobs/scheduler.hpp"
#include <algorithm>
#include <atomic>
#include <utility>

namespace jobs {
enum class State : unsigned char { waiting, ready, running, done, failed, cancelled };

struct Record {
    State state = State::waiting;
    std::function<void()> work;
    std::size_t blockers = 0;     // Jobs it runs after that have not ended.
    std::vector<Job> dependents;  // Jobs that run after it.
    std::exception_ptr error;
};

namespace {
bool ended(State state) { return state == State::done || state == State::failed || state == State::cancelled; }

std::exception_ptr run(std::function<void()>& work) {
    try {
        work();
    } catch (...) {
        return std::current_exception();
    }
    return nullptr;
}
}

Scheduler::Scheduler(std::size_t workers, std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0) throw std::invalid_argument("a scheduler needs room for at least one job");
    threads_.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i) threads_.emplace_back(&Scheduler::work, this);
}

Scheduler::~Scheduler() { shutdown(); }

Job Scheduler::submit(std::function<void()> work, std::vector<Job> after) {
    const Job job = std::make_shared<Record>();
    job->work = std::move(work);
    std::unique_lock lock(mutex_);
    if (!stopping_ && queued_ >= capacity_) {
        ++waits_;
        room_.wait(lock, [&] { return queued_ < capacity_ || stopping_; });
    }
    if (stopping_) throw std::logic_error("a job was submitted to a scheduler that has shut down");
    ++queued_;
    for (const Job& before : after) {
        if (before->state == State::done) continue;
        if (ended(before->state)) {
            end(*job, before->state, before->error);
            return job;
        }
        ++job->blockers;
        before->dependents.push_back(job);
    }
    if (job->blockers > 0) return job;
    if (threads_.empty()) {
        --queued_;
        job->state = State::running;
        std::function<void()> serial = std::move(job->work);
        lock.unlock();
        std::exception_ptr error = run(serial);
        serial = nullptr;
        lock.lock();
        end(*job, error ? State::failed : State::done, std::move(error));
        return job;
    }
    job->state = State::ready;
    ready_jobs_.push_back(job);
    ready_.notify_one();
    return job;
}

void Scheduler::wait(const Job& job) {
    std::unique_lock lock(mutex_);
    ended_.wait(lock, [&] { return ended(job->state); });
    if (job->state == State::cancelled) throw Cancelled();
    if (job->error) std::rethrow_exception(job->error);
}

bool Scheduler::cancel(const Job& job) {
    const std::lock_guard lock(mutex_);
    if (job->state != State::waiting && job->state != State::ready) return false;
    end(*job, State::cancelled, nullptr);
    return true;
}

void Scheduler::shutdown() {
    {
        const std::lock_guard lock(mutex_);
        if (stopping_) return;
        stopping_ = true;
        // Each ready job takes the jobs waiting for it along. A job waiting for a running one is
        // cancelled when that one ends.
        for (const Job& job : ready_jobs_) {
            if (job->state == State::ready) end(*job, State::cancelled, nullptr);
        }
    }
    ready_.notify_all();
    room_.notify_all();
    for (std::thread& thread : threads_) thread.join();
}

std::size_t Scheduler::workers() const { return threads_.size(); }

std::size_t Scheduler::queued() const {
    const std::lock_guard lock(mutex_);
    return queued_;
}

std::size_t Scheduler::waits() const {
    const std::lock_guard lock(mutex_);
    return waits_;
}

void Scheduler::work() {
    std::unique_lock lock(mutex_);
    for (;;) {
        ready_.wait(lock, [&] { return !ready_jobs_.empty() || stopping_; });
        if (ready_jobs_.empty()) return;
        const Job job = std::move(ready_jobs_.front());
        ready_jobs_.pop_front();
        if (job->state != State::ready) continue;  // Cancelled while it waited.
        --queued_;
        room_.notify_one();
        job->state = State::running;
        std::function<void()> work = std::move(job->work);
        lock.unlock();
        std::exception_ptr error = run(work);
        work = nullptr;  // Its captures go outside the lock.
        lock.lock();
        end(*job, error ? State::failed : State::done, std::move(error));
    }
}

// Under the lock. A dependent of a job that did not complete ends as it did; one whose last
// blocker completed is ready, or cancelled once shutting down.
void Scheduler::end(Record& job, State state, std::exception_ptr error) {
    if (job.state == State::waiting || job.state == State::ready) {
        --queued_;
        room_.notify_one();
    }
    job.state = state;
    job.error = std::move(error);
    job.work = nullptr;
    for (const Job& dependent : std::exchange(job.dependents, {})) {
        if (ended(dependent->state)) continue;
        if (state != State::done) {
            end(*dependent, state, job.error);
        } else if (--dependent->blockers == 0) {
            if (stopping_) {
                end(*dependent, State::cancelled, nullptr);
            } else {
                dependent->state = State::ready;
                ready_jobs_.push_back(dependent);
                ready_.notify_one();
            }
        }
    }
    ended_.notify_all();
}

void parallel_for(Scheduler& scheduler, std::size_t count, const std::function<void(std::size_t)>& work) {
    std::atomic<std::size_t> next{0};
    const auto claim = [&] {
        for (std::size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < count;) work(i);
    };
    std::vector<Job> helpers;
    std::exception_ptr error;
    try {
        const std::size_t wanted = std::min(scheduler.workers(), count > 0 ? count - 1 : 0);
        for (std::size_t i = 0; i < wanted; ++i) helpers.push_back(scheduler.submit(claim));
        claim();
    } catch (...) {
        error = std::current_exception();
        next = count;
    }
    for (const Job& helper : helpers) {
        if (scheduler.cancel(helper)) continue;
        try {
            scheduler.wait(helper);
        } catch (...) {
            if (!error) error = std::current_exception();
        }
    }
    if (error) std::rethrow_exception(error);
}
}
