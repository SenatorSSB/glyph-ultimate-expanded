#include "core/InputMode.hpp"

#include "core/socd.hpp"
#include "core/state.hpp"
#include "util/state_util.hpp"

namespace {
struct DirectionPair { Button negative, positive; };
constexpr DirectionPair smash_axes[] = {
    {BTN_LF3, BTN_LF1}, {BTN_LF2, BTN_RF4}, {BTN_RT3, BTN_RT5}, {BTN_RT2, BTN_RT4}
};
constexpr DirectionPair fgc_axes[] = {
    {BTN_LF3, BTN_LF1}, {BTN_LF2, BTN_LT1}, {BTN_RT3, BTN_RT5}, {BTN_RT2, BTN_RT4}
};

// The legacy policy can address only a direction axis hardwired by this mode.
// Configurable keyboard/custom sinks and Ultimate have no generic pair engine.
const DirectionPair *LegacyAxes(GameModeId mode, unsigned &count) {
    count = 4;
    switch (mode) {
        case MODE_MELEE: case MODE_PROJECT_M: case MODE_RIVALS_OF_AETHER: case MODE_RIVALS2:
            return smash_axes;
        case MODE_64:
            count = 2;
            return smash_axes;
        case MODE_FGC:
            return fgc_axes;
        default:
            count = 0;
            return nullptr;
    }
}
} // namespace

InputMode::InputMode() {}

GameModeConfig *InputMode::GetConfig() {
    return _config;
}

void InputMode::SetConfig(GameModeConfig &config) {
    _config = &config;
    for (unsigned i = 0; i < 4; ++i) {
        _socd_states[i] = {};
        _axis_policies[i] = 0;
    }
    unsigned count;
    const DirectionPair *axes = LegacyAxes(config.mode_id, count);
    if (!count || config.socd_pairs_count > 10) return;
    uint8_t policies[4] = {};
    unsigned seen = 0;
    for (unsigned i = 0; i < config.socd_pairs_count; ++i) {
        const SocdPair &pair = config.socd_pairs[i];
        unsigned axis = 0;
        for (; axis < count; ++axis) {
            const DirectionPair &p = axes[axis];
            const bool forward = pair.button_dir1 == p.negative && pair.button_dir2 == p.positive;
            const bool reverse = pair.button_dir1 == p.positive && pair.button_dir2 == p.negative;
            if (forward || reverse) {
                if ((seen & (1u << axis)) || unsigned(pair.socd_type) > 5) return;
                seen |= 1u << axis;
                policies[axis] = uint8_t(pair.socd_type) | (reverse ? 8 : 0);
                break;
            }
        }
        // Refuse the entire policy list if any pair lacks a canonical owner.
        if (axis == count) return;
    }
    for (unsigned i = 0; i < count; ++i) _axis_policies[i] = policies[i];
}

void InputMode::HandleSocd(InputState &inputs) {
    if (!_config) return;
    unsigned count;
    const DirectionPair *axes = LegacyAxes(_config->mode_id, count);
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t policy = _axis_policies[i];
        const Button first = policy & 8 ? axes[i].positive : axes[i].negative;
        const Button second = policy & 8 ? axes[i].negative : axes[i].positive;
        switch (policy & 7) {
            case SOCD_NEUTRAL: socd::neutral(inputs, first, second); break;
            case SOCD_2IP: socd::second_input_priority(inputs, first, second, _socd_states[i]); break;
            case SOCD_2IP_NO_REAC: socd::second_input_priority_no_reactivation(inputs, first, second, _socd_states[i]); break;
            case SOCD_DIR1_PRIORITY: socd::dir1_priority(inputs, first, second); break;
            case SOCD_DIR2_PRIORITY: socd::dir1_priority(inputs, second, first); break;
        }
    }
}

void InputMode::HandleRemap(const InputState &original_inputs, InputState &remapped_inputs) {
    if (_config == nullptr) {
        return;
    }
    remapped_inputs.buttons = 0;

    // Keep track of which buttons have been remapped so that we can prevent macro remapping.
    uint64_t physical_buttons_already_remapped = 0;
    for (size_t i = 0; i < _config->button_remapping_count; i++) {
        const ButtonRemap &remapping = _config->button_remapping[i];
        // If this physical button was already remapped to something else, ignore this remapping.
        // This is to prevent creating macro behaviour through remapping.
        if (get_button(physical_buttons_already_remapped, remapping.physical_button)) {
            continue;
        }

        // Either use the value of the physical button, or if the physical button is not pressed,
        // but the target button has another physical button remapped to it, and is considered to be
        // pressed, leave it as pressed.
        bool should_be_pressed = get_button(original_inputs.buttons, remapping.physical_button) ||
                                 get_button(remapped_inputs.buttons, remapping.activates);
        set_button(remapped_inputs.buttons, remapping.activates, should_be_pressed);

        // Track which buttons have been remapped.
        set_button(physical_buttons_already_remapped, remapping.physical_button, true);
    }

    // Copy over original button states for buttons that were not remapped.
    remapped_inputs.buttons |= original_inputs.buttons & ~physical_buttons_already_remapped;
}
