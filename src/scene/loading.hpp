#pragma once
#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace scene {
// Decoded resources on their way from a loading thread to the thread that uploads them. Each
// loaded world has a generation; starting the next one makes the earlier one's work stale, and
// the queue never holds or hands out stale work. Frames take what has arrived, so what a frame
// gets depends on thread timing: the queue is for presentation only. Work the simulation can
// observe is applied at a tick boundary instead (jobs/scheduler.hpp).
//
// The queue holds items of at most limit bytes in all, or one item if it alone is larger. A
// loader that gets that far ahead of uploading waits in push until take makes room.
template <typename Item>
class LoadQueue {
public:
    explicit LoadQueue(std::size_t limit) : limit_(limit) {}

    // Starts a new world and returns its generation. Queued items are dropped, and push returns
    // false for earlier generations, including to loaders waiting in it.
    std::uint64_t next_world() {
        std::uint64_t generation;
        {
            const std::lock_guard lock(mutex_);
            generation = ++generation_;
            items_.clear();
            waits_ = peak_ = 0;
            bytes_ = 0;
        }
        space_.notify_all();
        return generation;
    }

    // Whether work for generation is still wanted.
    bool current(std::uint64_t generation) const {
        const std::lock_guard lock(mutex_);
        return generation == generation_;
    }

    // Queues an item of the given size for generation, first waiting for room. Returns false
    // without queuing it if generation is not current, or stops being current while it waits.
    bool push(std::uint64_t generation, Item item, std::size_t bytes) {
        std::unique_lock lock(mutex_);
        const auto room = [&] { return generation != generation_ || bytes_ == 0 || bytes_ + bytes <= limit_; };
        if (!room()) {
            ++waits_;
            space_.wait(lock, room);
        }
        if (generation != generation_) return false;
        items_.push_back({std::move(item), bytes});
        bytes_ += bytes;
        peak_ = std::max(peak_, bytes_);
        return true;
    }

    // Removes items in order while their sizes add up to at most budget and at most count of them
    // have a size. Items without one, which carry nothing to upload, are always taken. The first
    // item with a size is taken even if it alone is larger, so that every item is eventually taken.
    std::vector<Item> take(std::size_t budget, std::size_t count) {
        std::vector<Item> taken;
        {
            const std::lock_guard lock(mutex_);
            std::size_t total = 0, sized = 0;
            while (!items_.empty()) {
                const std::size_t bytes = items_.front().bytes;
                if (bytes > 0 && sized > 0 && (total + bytes > budget || sized == count)) break;
                total += bytes;
                sized += bytes > 0 ? 1 : 0;
                bytes_ -= bytes;
                taken.push_back(std::move(items_.front().item));
                items_.pop_front();
            }
        }
        if (!taken.empty()) space_.notify_all();
        return taken;
    }

    // The bytes queued now.
    std::size_t bytes() const {
        const std::lock_guard lock(mutex_);
        return bytes_;
    }
    // The most bytes queued at once, and how many pushes have had to wait for room, in this world.
    std::size_t peak_bytes() const {
        const std::lock_guard lock(mutex_);
        return peak_;
    }
    std::size_t waits() const {
        const std::lock_guard lock(mutex_);
        return waits_;
    }

private:
    struct Entry {
        Item item;
        std::size_t bytes;
    };
    mutable std::mutex mutex_;
    std::condition_variable space_;
    std::deque<Entry> items_;
    std::size_t limit_, bytes_ = 0, peak_ = 0, waits_ = 0;
    std::uint64_t generation_ = 0;
};
}
