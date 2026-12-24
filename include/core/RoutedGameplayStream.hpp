#pragma once

#include "modes/UltimateRoutedAxis.hpp"
#include <atomic>

// Each backend owns its evaluation stream. The gameplay core is the sole
// writer of histories. A menu on the display core can request retirement.
struct RoutedGameplayStream {
    ultimate_routed::AxisState axes[4]{};
    uint32_t activation = 0;
    uint32_t session = 0;
    std::atomic<bool> attachment_changed{false};

    void Retire() {
        for (auto &axis : axes) axis = {};
        activation = 0;
    }
};
static_assert(sizeof(RoutedGameplayStream) <= 16, "routed gameplay stream budget");
