// ABI3 execution. Prepare has validated every count, reference and offset.
struct BundleContributions {
    uint16_t modifiers = 0;
    uint8_t directions = 0;
};

BundleContributions SelectBundles(const PreparedView &view, const ResolvedInputContext &context,
                                  FrameState &frame) {
    const uint8_t *group = view.body + view.rule_offset;
    const uint8_t *alternative = view.body + view.binding_offset;
    BundleContributions selected{};
    for (unsigned i = 0; i < view.body[11]; ++i, group += 3) {
        const unsigned count = group[2];
        if (context.original.buttons & (uint64_t{1} << (group[0] - 1))) {
            uint8_t index = group[1];
            for (unsigned j = 0; j < count; ++j) {
                if (frame.Role(alternative[2*j])) {
                    index = alternative[2*j + 1];
                    break;
                }
            }
            const uint8_t *bundle = view.body + view.source_offset + 4*index;
            selected.directions |= bundle[0];
            frame.buttons |= Read16(bundle + 1);
            if (bundle[3]) selected.modifiers |= 1u << (bundle[3] - 1);
        }
        alternative += 2*count;
    }
    return selected;
}

// Zero selects the neutral column or row. With Off and both cardinal bits set,
// the left-before-right / down-before-up convention selects the negative side.
unsigned LookupDimension(const FrameState &frame, unsigned source, unsigned dimension) {
    if (!source) return 1;
    const bool *sides = frame.cardinal_activations + 4*(source - 1) + 2*dimension;
    return sides[0] ? 0 : sides[1] ? 2 : 1;
}

void ApplyCoordinateEffects(const PreparedView &view, const ResolvedInputContext &context,
                            const FrameState &frame, uint16_t modifiers, uint8_t active_axes,
                            OutputState &output) {
    const uint8_t *effect = view.body + view.effect_offset;
    unsigned won = 0;
    for (unsigned i = 0; i < view.effect_count && won != 3; ++i, effect += 12) {
        const unsigned target = effect[0], required = Read16(effect + 4);
        const uint8_t selectors = effect[9];
        if ((won & (1u << target)) ||
            (modifiers & required) != required || (modifiers & Read16(effect + 6)) ||
            (active_axes & effect[10]) != effect[10] || (active_axes & effect[11]) ||
            ((selectors & 32) && frame.ls_route_bypass) ||
            !Value(Read16(effect + 2),context,frame)) continue;

        const unsigned asset = effect[8];
        const uint8_t *point = view.body + view.table_offset;
        if (selectors & 16) {
            point += 18*view.body[15] + 2*asset;
        } else {
            const unsigned column = LookupDimension(frame,selectors & 3,0);
            const unsigned row = LookupDimension(frame,(selectors >> 2) & 3,1);
            point += 18*asset + 2*(3*row + column);
        }
        output.analog_axes[2*target] = point[0];
        output.analog_axes[2*target + 1] = point[1];
        won |= 1u << target;
    }
}

void ApplyTriggerRules(const PreparedView &view, const ResolvedInputContext &context,
                       const FrameState &frame, OutputState &output) {
    output.triggerLAnalog = output.triggerRAnalog = 0;
    unsigned won = 0;
    const uint8_t *rule = view.body + view.mask_offset;
    for (unsigned i = 0; i < view.body[18] && won != 3; ++i, rule += 5) {
        const unsigned target = rule[0];
        if (!(won & (1u << target)) && Value(Read16(rule + 2),context,frame)) {
            output.analog_axes[4 + target] = rule[4];
            won |= 1u << target;
        }
    }
}

bool EvaluateBundles(const PreparedView &view, const ResolvedInputContext &context, ControllerMode &mode,
                     OutputState &output, ultimate_routed::AxisState (&axes)[4]) {
    if (!view.published || !IsOwnedView(view)) {
        Neutral(output);
        return false;
    }
    const uint32_t generation = view.generation;
    FrameState frame{};
    frame.program = &view;
    Conditions(0,view.condition_count,context,frame);
    const auto selected = SelectBundles(view,context,frame);
    ultimate_routed::AxisState next[4];
    uint8_t active_axes = 0;
    for (unsigned axis = 0; axis < 4; ++axis) {
        // No directions held clears the axis and its history for every SOCD
        // policy. Both next and the frame already start at zero.
        const uint8_t held = (selected.directions >> (2*axis)) & 3;
        if (!held) continue;
        const auto step = ultimate_routed::Step(static_cast<ultimate_routed::Policy>(view.body[20 + axis]),
                                               axes[axis], held);
        next[axis] = step.next;
        frame.cardinal_activations[2*axis] = step.cleaned & 1;
        frame.cardinal_activations[2*axis + 1] = step.cleaned & 2;
        if (step.cleaned) active_axes |= 1u << axis;
    }
    UpdateDirections(mode,output,frame);
    ProjectDigital(view,context,output,frame);
    ApplyCoordinateEffects(view,context,frame,selected.modifiers,active_axes,output);
    ApplyTriggerRules(view,context,frame,output);
    ApplyNunchuk(context,output,frame);
    if (view.generation != generation || !view.published || !IsOwnedView(view)) {
        Neutral(output);
        return false;
    }
    for (unsigned axis = 0; axis < 4; ++axis) axes[axis] = next[axis];
    return true;
}
