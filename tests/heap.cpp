#include "heap.hpp"
#include <cstdlib>
#include <new>
#ifdef _WIN32
#include <malloc.h>
#else
#include <malloc/malloc.h>
#endif

// Sizes come from the C heap, which also frees blocks another module allocated.
std::atomic<std::ptrdiff_t> heap_in_use{0}, heap_peak{0};

namespace {
std::ptrdiff_t block_size(void* block) {
#ifdef _WIN32
    return static_cast<std::ptrdiff_t>(_msize(block));
#else
    return static_cast<std::ptrdiff_t>(malloc_size(block));
#endif
}
}

void* operator new(std::size_t size) {
    void* block = std::malloc(size == 0 ? 1 : size);
    if (!block) throw std::bad_alloc();
    const std::ptrdiff_t in_use = heap_in_use += block_size(block);
    for (std::ptrdiff_t peak = heap_peak; in_use > peak && !heap_peak.compare_exchange_weak(peak, in_use);) {}
    return block;
}
void* operator new[](std::size_t size) { return operator new(size); }
void operator delete(void* block) noexcept {
    if (!block) return;
    heap_in_use -= block_size(block);
    std::free(block);
}
void operator delete[](void* block) noexcept { operator delete(block); }
void operator delete(void* block, std::size_t) noexcept { operator delete(block); }
void operator delete[](void* block, std::size_t) noexcept { operator delete(block); }
