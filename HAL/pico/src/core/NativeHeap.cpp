#include "core/NativeHeap.hpp"

#if GLYPH_NATIVE_TARGET_METRICS && !defined(GLYPH_NATIVE_METRICS_HOST)
#include <atomic>
#include <cstddef>
#include <malloc.h>
#include <pico/mutex.h>
#include <hardware/sync.h>

// The pinned Arduino-Pico lock.cpp uses this recursive mutex for Newlib.
// _malloc_r updates arena/peak when it grows and _malloc_trim_r updates
// arena when it shrinks. No mallinfo() free-list walk or _sbrk(0) call.
extern volatile bool __freeRTOSinitted;
extern "C" {
extern char __end__, __StackLimit;
extern recursive_mutex_t __lock___malloc_recursive_mutex;
extern char *__malloc_sbrk_base;
extern struct mallinfo __malloc_current_mallinfo;
extern size_t __malloc_max_sbrked_mem;
void *__real__malloc_r(struct _reent *, size_t);
void *__real__calloc_r(struct _reent *, size_t, size_t);
void *__real__realloc_r(struct _reent *, void *, size_t);
}

namespace {
// Independent sticky stores avoid a shared read-modify-write on Cortex-M0+.
// A nested allocator failure can set more than one bit. These are indications
// of NULL returns for nonzero requests, not a count of failed user actions.
std::atomic<uint8_t> malloc_failed{0}, calloc_failed{0}, realloc_failed{0};

void PutWord(uint8_t *out, uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<uint8_t>(n >> (8 * i));
}

void SampleHeap(uint8_t *out, uintptr_t begin, uintptr_t end) {
    using namespace native_metrics;
    uint32_t arena = 0, peak = 0, capacity = 0, status = kHeapInvalid;
    auto &mutex = __lock___malloc_recursive_mutex;
    spin_lock_t *guard = mutex.core.spin_lock;
    if (!__freeRTOSinitted && guard && begin < end && end - begin <= UINT32_MAX) {
        // SDK recursive_mutex_try_enter spins on the owner guard. Use its
        // RP2040 single-read claim once instead. While held, a free mutex
        // cannot be acquired. Never touch the owner, recursion depth or heap.
        const uint32_t saved = save_and_disable_interrupts();
        if (*guard) {
            __mem_fence_acquire();
            if (mutex.owner == LOCK_INVALID_OWNER_ID && !mutex.enter_count) {
                const uintptr_t base = reinterpret_cast<uintptr_t>(__malloc_sbrk_base);
                const size_t current = __malloc_current_mallinfo.arena;
                const size_t highest = __malloc_max_sbrked_mem;
                if (base == begin && current && current <= highest && highest <= end - begin) {
                    arena = current;
                    peak = highest;
                    capacity = end - begin;
                    status = kHeapValid;
                }
            } else {
                status = kHeapBusy;
            }
            spin_unlock_unsafe(guard);
        } else {
            status = kHeapBusy;
        }
        restore_interrupts(saved);
    }
    const uint32_t failures = malloc_failed.load(std::memory_order_acquire) |
                              calloc_failed.load(std::memory_order_acquire) |
                              realloc_failed.load(std::memory_order_acquire);
    PutWord(out, arena);
    PutWord(out + 4, peak);
    PutWord(out + 8, capacity);
    PutWord(out + 12, status | failures);
}
}

void native_metrics::EncodeHeap(uint8_t *out) {
    SampleHeap(out, reinterpret_cast<uintptr_t>(&__end__), reinterpret_cast<uintptr_t>(&__StackLimit));
}

// Keep Arduino's own malloc/calloc/realloc interrupt wrappers and Newlib
// lock behavior intact. Each allocator is invoked once with its original args.
extern "C" void *__wrap__malloc_r(struct _reent *r, size_t n) {
    void *p = __real__malloc_r(r, n);
    if (!p && n) malloc_failed.store(native_metrics::kMallocFailed, std::memory_order_release);
    return p;
}

extern "C" void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size) {
    void *p = __real__calloc_r(r, n, size);
    if (!p && n && size) calloc_failed.store(native_metrics::kCallocFailed, std::memory_order_release);
    return p;
}

extern "C" void *__wrap__realloc_r(struct _reent *r, void *old, size_t n) {
    void *p = __real__realloc_r(r, old, n);
    if (!p && n) realloc_failed.store(native_metrics::kReallocFailed, std::memory_order_release);
    return p;
}
#endif
