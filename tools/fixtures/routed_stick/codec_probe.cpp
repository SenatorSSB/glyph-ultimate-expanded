// Host boundary for decoder agreement and independent construction of the minimum ABI3 fixture.
#include "modes/UltimateNativeProfile.hpp"
#include "comms/NintendoSwitchBackend.hpp"
#include "modes/UltimateRoutedAxis.hpp"
#include <algorithm>
#include <cstring>

extern "C" void switch_sticks(const uint8_t *input, uint8_t *wire) {
    OutputState output{};
    output.leftStickX=input[0]; output.leftStickY=input[1];
    output.rightStickX=input[2]; output.rightStickY=input[3];
    switch_gamepad_report_t report{};
    report.a=true;
    report.hat=SWITCH_HAT_CENTERED;
    switch_report::SetSticks(report,output);
    std::memcpy(wire,&report,sizeof(report));
}

extern "C" uint16_t axis_step(uint8_t policy, uint8_t state, uint8_t aggregate) {
    auto r = ultimate_routed::Step(static_cast<ultimate_routed::Policy>(policy), {state}, aggregate);
    return uint16_t(r.next.bits) << 8 | r.cleaned;
}

extern "C" bool admits(const uint8_t *body, unsigned size, const uint8_t *pairs, unsigned count,
                      unsigned socd_count, uint8_t *digest) {
    GameModeConfig row{};
    row.mode_id = MODE_ULTIMATE;
    if (count > sizeof(row.button_remapping) / sizeof(row.button_remapping[0]) || socd_count > 1)
        return false;
    row.button_remapping_count = count;
    for (unsigned i = 0; i < count; ++i) {
        row.button_remapping[i].physical_button = static_cast<Button>(pairs[i*2]);
        row.button_remapping[i].activates = static_cast<Button>(pairs[i*2+1]);
    }
    row.socd_pairs_count = socd_count;
    if (socd_count) {
        row.socd_pairs[0].button_dir1 = BTN_LF3;
        row.socd_pairs[0].button_dir2 = BTN_LF1;
    }
    ultimate_native::PreparedView view{};
    if (!ultimate_native::Prepare(body, size, 1, view) ||
        view.engine_abi != ultimate_native::kBundleAbi ||
        !ultimate_native::ContextMatches(view, row)) return false;
    std::copy_n(view.body_digest, 32, digest);
    return true;
}

#include "modes/UltimateNativeEvaluator.hpp"

namespace {
class DirectionProbe : public ControllerMode {
 public:
    ultimate_native::PreparedView *invalidate = nullptr;
    void UpdateDirections(bool l, bool r, bool d, bool u, bool rl, bool rr, bool rd, bool ru,
                          uint8_t low, uint8_t center, uint8_t high, OutputState &out) override {
        ControllerMode::UpdateDirections(l,r,d,u,rl,rr,rd,ru,low,center,high,out);
        // Deterministic publication replacement after speculative selection.
        if (invalidate) ++invalidate->generation;
    }
 private:
    void UpdateDigitalOutputs(const InputState &, OutputState &) override {}
    void UpdateAnalogOutputs(const InputState &, OutputState &, CommunicationBackendId) override {}
};
}

// Independent calls retain only the four bytes explicitly passed back by the host.
extern "C" bool evaluate_sample(const uint8_t *body, unsigned size, uint8_t *history,
                                uint64_t buttons, uint64_t remapped, uint8_t tail,
                                int8_t nx, int8_t ny, uint8_t fault, uint32_t *mask, uint8_t *coords) {
    ultimate_native::PreparedView prepared{};
    ultimate_native::OwnedProgram program{};
    if (!ultimate_native::Prepare(body,size,37,prepared) ||
        !ultimate_native::CopyProgram(prepared,program,37,true)) return false;
    DirectionProbe mode;
    InputState original{}, pre{};
    original.buttons = buttons;
    pre.buttons = remapped;
    pre.nunchuk_buttons = tail;
    pre.nunchuk_x = nx;
    pre.nunchuk_y = ny;
    ResolvedInputContext input{original,pre,pre};
    ultimate_routed::AxisState state[4];
    for (unsigned i=0; i<4; ++i) state[i].bits = history[i];
    if (fault == 1) program.view.valid = false;
    if (fault == 2) mode.invalidate = &program.view;
    OutputState out{};
    out.buttons = 0xa0030000;
    const bool ok = ultimate_native::EvaluateRouted(program.view,input,mode,out,state);
    for (unsigned i=0; i<4; ++i) history[i] = state[i].bits;
    *mask = out.buttons;
    std::copy_n(out.analog_axes,6,coords);
    return ok;
}

#include "core/Sha256.hpp"

// Independent golden wire construction for the minimum standalone program.
// No target parser/offset metadata or Python compiler bytes inform this encoder.
extern "C" size_t encode_minimum_abi3(uint8_t *out, size_t capacity) {
    constexpr size_t length = 104 + 2 + 2*12;
    if (capacity < length) return 0;
    std::fill_n(out, length, 0);
    std::memcpy(out, "GNP5", 4);
    out[4] = out[6] = 3;
    out[8] = length;
    out[16] = 1; // one fixed asset
    out[17] = 2; // per-stick fallbacks
    GameModeConfig row{};
    row.mode_id = MODE_ULTIMATE;
    if (!ultimate_native::ContextDigest(row, out+28)) return 0;
    out[104] = out[105] = 128;
    for (unsigned target = 0; target < 2; ++target) {
        uint8_t *fallback = out + 106 + 12*target;
        fallback[0] = target;
        fallback[1] = 255;
        fallback[2] = fallback[3] = 255;
        fallback[9] = 16;
    }
    const char domain[] = "Glyph.Native.Program.v3";
    Sha256 hash;
    hash.Update(domain, sizeof(domain));
    hash.Update(out, 60);
    hash.Update(out+92, length-92);
    hash.Final(out+60);
    return length;
}
