#pragma once
#include <stdint.h>

namespace key_lighting {
// Button IDs start at 1. The bit mask includes the thumbs and menu keys.
inline uint8_t level(uint64_t down, unsigned key) {
    return key && key <= 64 && (down & (uint64_t(1) << (key - 1))) ? 255 : 31;
}

// One cycle every 2^22 microseconds. The timer wraps at a cycle boundary.
// Ease the triangle near both ends. Leave a small glow at the trough.
inline uint8_t pulse(uint32_t micros) {
    unsigned phase = (micros >> 13) & 511;
    unsigned t = phase <= 255 ? phase : 511 - phase;
    return 16 + (t * t * (765 - 2 * t) * 239u) / (255u * 255u * 255u);
}
}
