#pragma once
#include <cstdint>

namespace ultimate_routed {
enum class Policy : uint8_t { Off, Neutral, PreferNegative, PreferPositive, Last, LastNoReactivation };

// Previous aggregate, overlap winner and logical locks occupy two bits each.
struct AxisState { uint8_t bits = 0; };
struct AxisStep { AxisState next; uint8_t cleaned; };

inline AxisStep Step(Policy policy, AxisState state, uint8_t aggregate) {
    constexpr uint8_t both = 3;
    const uint8_t held = aggregate & both;
    if (policy < Policy::Last) {
        uint8_t output = held;
        if (held == both) {
            switch (policy) {
                case Policy::Neutral: output = 0; break;
                case Policy::PreferNegative: output = 1; break;
                case Policy::PreferPositive: output = 2; break;
                default: break;
            }
        }
        return {{}, output};
    }
    const uint8_t rise = held & ~state.bits;
    uint8_t locked = held & (state.bits >> 4);
    uint8_t winner = (state.bits >> 2) & both;
    if (held != both) {
        winner = held & ~locked;
    } else if (rise == both) {
        winner = 0;
    } else if (rise) {
        winner = rise;
        if (policy == Policy::LastNoReactivation) locked |= both ^ rise;
    }
    return {{static_cast<uint8_t>(held | (winner << 2) | (locked << 4))}, winner};
}
} // namespace ultimate_routed
