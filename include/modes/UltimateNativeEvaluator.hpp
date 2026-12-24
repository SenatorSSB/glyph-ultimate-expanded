#pragma once
#include "modes/UltimateNativeProfile.hpp"
#include "core/ControllerMode.hpp"
#include "modes/UltimateRoutedAxis.hpp"

namespace ultimate_native {
// Fixed finite frame state. Canonical immutable program bytes are the semantic
// input; no parser, allocation, filesystem or publication occurs during evaluation.
struct FrameState {
    const PreparedView *program;
    uint32_t role_bits[3] = {};
    bool Role(unsigned index) const {
        return (role_bits[index / 32] & (uint32_t{1} << (index % 32))) != 0;
    }
    void ActivateRole(unsigned index) {
        role_bits[index / 32] |= uint32_t{1} << (index % 32);
    }
    bool cardinal_activations[8] = {};
    uint32_t buttons=0;
    bool ls_route_bypass=false;
};
void Neutral(OutputState &);
bool EvaluateRouted(const PreparedView &, const ResolvedInputContext &, ControllerMode &, OutputState &,
                    ultimate_routed::AxisState (&axes)[4]);
} // namespace ultimate_native
