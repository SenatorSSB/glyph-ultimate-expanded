#include "modes/UltimateNativeEvaluator.hpp"

namespace ultimate_native {
namespace {
bool Value(uint16_t t,const ResolvedInputContext &c,const FrameState &f) {
    if(t==0) return false;
    if(t==kTrue) return true;
    const uint16_t id=t&0xfff;
    switch(t&0xf000) {
        case 0: return (c.original.buttons & (uint64_t{1}<<(id-1)))!=0;
        case 0x1000: return (c.remapped.buttons & (uint64_t{1}<<(id-1)))!=0;
        case 0x3000: return f.Role(id-1);
        default: return false; // Preparation rejects this vocabulary.
    }
}
void Conditions(uint8_t first,uint8_t end,const ResolvedInputContext &c,FrameState &f) {
    const auto &v=*f.program;
    for(uint8_t i=first;i<end;++i) {
        const uint8_t *p=v.body+v.condition_token_offsets[i];bool active=true,any=false;
        for(uint8_t j=0;j<v.all_counts[i];++j,p+=2) active=Value(Read16(p),c,f)&&active;
        for(uint8_t j=0;j<v.any_counts[i];++j,p+=2) any=Value(Read16(p),c,f)||any;
        active=active&&(!v.any_counts[i]||any);
        for(uint8_t j=0;j<v.none_counts[i];++j,p+=2) active=!Value(Read16(p),c,f)&&active;
        // Each topologically ordered role is evaluated once per zeroed frame.
        if (active) f.ActivateRole(i);
    }
}
}
void Neutral(OutputState &o) { o.buttons=0;o.leftStickX=o.leftStickY=o.rightStickX=o.rightStickY=128;o.triggerLAnalog=o.triggerRAnalog=0; }
namespace {
void UpdateDirections(ControllerMode &mode, OutputState &o, const FrameState &f) {
    mode.UpdateDirections(f.cardinal_activations[0],f.cardinal_activations[1],f.cardinal_activations[2],f.cardinal_activations[3],
        f.cardinal_activations[4],f.cardinal_activations[5],f.cardinal_activations[6],f.cardinal_activations[7],28,128,228,o);
}

void ProjectDigital(const PreparedView &v, const ResolvedInputContext &c, OutputState &o, FrameState &f) {
    // Wire bits 12–13 are L3/R3. OutputState reserves 12–15 for the D-pad.
    // Replace both clicks every frame, including the frame that releases them.
    o.buttons=(o.buttons&0xf0000000u)|(f.buttons&0xfffu)|((f.buttons&0x3000u)<<4);
    const auto dpad = Value(v.dpad_gate,c,f) ? v.dpad_flags : 0;
    f.ls_route_bypass=dpad&2;
    if(dpad&1) {
        o.dpadLeft=f.cardinal_activations[0];o.dpadRight=f.cardinal_activations[1];
        o.dpadDown=f.cardinal_activations[2];o.dpadUp=f.cardinal_activations[3];
    }
    if(Value(v.ls_digital_gate,c,f)&&!(dpad&4)) {
        o.leftStickLeft=f.cardinal_activations[0];o.leftStickRight=f.cardinal_activations[1];
        o.leftStickDown=f.cardinal_activations[2];o.leftStickUp=f.cardinal_activations[3];
    }
    if(Value(v.rs_digital_gate,c,f)) {
        o.rightStickLeft=f.cardinal_activations[4];o.rightStickRight=f.cardinal_activations[5];
        o.rightStickDown=f.cardinal_activations[6];o.rightStickUp=f.cardinal_activations[7];
    }
}

void ApplyNunchuk(const ResolvedInputContext &c, OutputState &o, const FrameState &f) {
    // Preserve the source-backed tail after all native effects, using original
    // post-SOCD Nunchuk bytes, and RS activations before opposing-axis reduction.
    if(c.post.nunchuk_c) {
        o.dpadLeft|=f.cardinal_activations[4];o.dpadRight|=f.cardinal_activations[5];
        o.dpadDown|=f.cardinal_activations[6];o.dpadUp|=f.cardinal_activations[7];
        o.rightStickX=o.rightStickY=128;
    }
    if(c.post.nunchuk_connected) {o.leftStickX=c.post.nunchuk_x;o.leftStickY=c.post.nunchuk_y;}
}

#include "UltimateBundleEvaluator.inc"
} // namespace

bool EvaluateRouted(const PreparedView &v,const ResolvedInputContext &c,ControllerMode &mode,OutputState &o,
                    ultimate_routed::AxisState (&axes)[4]) {
    if (v.engine_abi == kBundleAbi) return EvaluateBundles(v,c,mode,o,axes);
    Neutral(o);
    return false;
}
static_assert(sizeof(FrameState)<=144,"native frame budget");
} // namespace ultimate_native
