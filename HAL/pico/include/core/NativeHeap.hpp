#pragma once
#include <cstdint>

namespace native_metrics {
// Four little-endian words: bytes committed to Newlib's arena, peak arena,
// linker capacity, flags. Busy/invalid states report three unavailable zero
// words. Committed space includes reusable blocks inside the arena.
constexpr uint32_t kHeapValid = 1, kHeapBusy = 2, kHeapInvalid = 4;
constexpr uint32_t kMallocFailed = 8, kCallocFailed = 16, kReallocFailed = 32;

#ifdef GLYPH_NATIVE_METRICS_HOST
inline void EncodeHeap(uint8_t *out) {
    // Deterministic host protocol fixture only.
    constexpr uint8_t sample[16] = {0, 16, 0, 0, 0, 32, 0, 0, 96, 234, 0, 0, 1, 0, 0, 0};
    for (unsigned i = 0; i < sizeof(sample); ++i) out[i] = sample[i];
}
#else
void EncodeHeap(uint8_t *out);
#endif
}
