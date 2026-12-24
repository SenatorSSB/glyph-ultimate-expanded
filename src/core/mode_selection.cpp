#include "core/NativeTargetMetrics.hpp"
#include "core/mode_selection.hpp"

#include "core/state.hpp"
#include "core/ProfileStore.hpp"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
#include "core/ProfileSelection.hpp"
#endif
#include "modes/CustomControllerMode.hpp"
#include "modes/CustomKeyboardMode.hpp"
#include "modes/FgcMode.hpp"
#include "modes/Melee20Button.hpp"
#include "modes/ProjectM.hpp"
#include "modes/RivalsOfAether.hpp"
#include "modes/Rivals2.hpp"
#include "modes/SenscopePrototype.hpp"
#include "modes/Ultimate.hpp"
#include "modes/64.hpp"
#include "prototypes/senscope/SenscopePrototypeBuildFlags.hpp"
#include "util/state_util.hpp"

#include <config.pb.h>
#include <type_traits>

Melee20Button melee_mode;
ProjectM projectm_mode;
Ultimate ultimate_mode;
FgcMode fgc_mode;
RivalsOfAether rivals_mode;
Rivals2 rivals2_mode;
CustomKeyboardMode keyboard_mode;
CustomControllerMode custom_mode;
Smash64 s64_mode;
SenscopePrototype senscope_prototype_mode;

namespace {

constexpr size_t kModeActivationMaskCapacity = 30;
static_assert(
    kModeActivationMaskCapacity == std::extent_v<decltype(Config::game_mode_configs)>,
    "mode activation cache must match generated Config capacity"
);
static_assert(kModeActivationMaskCapacity >= 13, "default mode set must fit activation cache");

} // namespace

uint64_t mode_activation_masks[kModeActivationMaskCapacity];

size_t current_mode_index = SIZE_MAX;
namespace {
ModeDestinationSelector destination_selector = nullptr;
bool mode_chord_consumed = false;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
uint32_t managed_chord_rows = 0;
size_t chord_rows = 0;
#endif
}
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
bool managed_chord_held(uint64_t buttons) {
    if (!managed_chord_rows) return false;
    if (buttons & (uint64_t(1) << (BTN_MB1 - 1))) {
        mode_chord_consumed = true;
        return false;
    }
    for (size_t row = 0; row < chord_rows; ++row) {
        if (all_buttons_held(buttons, mode_activation_masks[row]))
            return !mode_chord_consumed && (managed_chord_rows & (uint32_t(1) << row));
    }
    // FAST input samples also observe a release while the console is absent.
    mode_chord_consumed = false;
    return false;
}
#endif
void set_mode_destination_selector(ModeDestinationSelector selector) {
    destination_selector = selector;
}

namespace {

bool IsSenscopePrototypeManualDebugChordHeld(const InputState &inputs) {
    // Manual/debug-only chord, intentionally outside config/protobuf/default mode wiring.
    return inputs.lt1 && inputs.lt2 && inputs.mb1 && inputs.mb2;
}

bool TrySelectSenscopePrototypeManualDebugMode(
    CommunicationBackend **backends,
    size_t backends_count,
    const InputState &inputs
) {
    static bool was_manual_chord_held = false;
    const bool manual_chord_held = IsSenscopePrototypeManualDebugChordHeld(inputs);
    if (!manual_chord_held) {
        was_manual_chord_held = false;
        return false;
    }

    if (was_manual_chord_held) {
        return true;
    }

    was_manual_chord_held = true;
    current_mode_index = SIZE_MAX;
    for (size_t i = 0; i < backends_count; i++) {
        set_mode(backends[i], &senscope_prototype_mode);
    }

    return true;
}

} // namespace

void set_mode(CommunicationBackend *backend, ControllerMode *mode) {
    // Delete keyboard mode in case one is set, so we don't end up getting both controller and
    // keyboard inputs.
    current_kb_mode = nullptr;

    // Set new controller mode.
    backend->SetGameMode(mode);
}

void set_mode(CommunicationBackend *backend, KeyboardMode *mode) {
    // Only DInputBackend supports keyboard modes.
    if (backend->BackendId() != COMMS_BACKEND_DINPUT) {
        return;
    }

    // Delete and reassign current keyboard mode.
    current_kb_mode = mode;

    // Unset the current controller mode so backend only gives neutral inputs.
    backend->SetGameMode(mode);
}

void set_mode(CommunicationBackend *backend, GameModeConfig &mode_config, Config &config) {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // The executing identity must be the exact validated, boot-bound pair.
    // Failed activation never falls through to the embedded Ultimate engine.
    current_mode_index = SIZE_MAX;
    current_kb_mode = nullptr;
    backend->SetGameMode(nullptr);
    for (size_t i = 0; i < config.game_mode_configs_count; ++i) {
        if (&config.game_mode_configs[i] != &mode_config ||
            !profile_selection::Prepared(i, backend->BackendId())) continue;
        const auto *entry = profile_selection::FindEntry(profile_store, mode_config.ultimate_profile_id);
        if (!entry || !profile_selection::BoundPair(config, *entry, i, backend->BackendId())) return;
#if GLYPH_NATIVE_TARGET_METRICS
        const uint32_t activation_begin = native_metrics::Now();
#endif
        ProfileStore::Status status;
        const auto *profile = profile_store.Activate(entry->id, &status, &mode_config);
        const auto *view = profile_store.ActiveNativeView();
        if (status != ProfileStore::Status::Ok || !profile || !view ||
            view->engine_abi != ultimate_native::kBundleAbi ||
            profile_store.ActiveRevision() != entry->revision ||
            !ultimate_native::ContextMatches(*view, mode_config)) return;
        ultimate_mode.SetConfig(mode_config, profile, view);
        if (!ultimate_mode.HasNativeEngine() || ultimate_mode.NativeView() != view) return;
        current_mode_index = i;
        set_mode(backend, &ultimate_mode);
#if GLYPH_NATIVE_TARGET_METRICS
        native_metrics::RecordActivation(activation_begin, native_metrics::Now(),
            ultimate_mode.DiagnosticNativeGeneration(), true, false);
#endif
        return;
    }
#else
    // Called by backend initialization only. Remember the selected Config row
    // without changing the persisted destination or resolving another profile.
    for (size_t i = 0; i < config.game_mode_configs_count; ++i) {
        if (&config.game_mode_configs[i] == &mode_config) current_mode_index = i;
    }
    switch (mode_config.mode_id) {
        case MODE_MELEE:
            melee_mode.SetConfig(mode_config, config.melee_options);
            set_mode(backend, &melee_mode);
            break;
        case MODE_PROJECT_M:
            projectm_mode.SetConfig(mode_config, config.project_m_options);
            set_mode(backend, &projectm_mode);
            break;
        case MODE_ULTIMATE:
            if (config.ultimate_profile_store_format == ProfileStore::kCompactConfigFormat) {
#if GLYPH_NATIVE_TARGET_METRICS
                const bool native_selected = mode_config.ultimate_profile_engine == 1;
                const uint32_t activation_begin = native_selected ? native_metrics::Now() : 0;
#endif
                ProfileStore::Status status;
                const UltimateProfile *profile = profile_store.Activate(mode_config.ultimate_profile_id, &status, &mode_config);
                // A failed selected record remains diagnostic in the store; the
                // runtime uses only the established source-owned fallback.
                if (mode_config.ultimate_profile_id != 0 && status != ProfileStore::Status::Ok &&
                    status != ProfileStore::Status::RecoveredPrevious) profile = nullptr;
                ultimate_mode.SetConfig(mode_config, profile, profile_store.ActiveNativeView());
                set_mode(backend, &ultimate_mode);
#if GLYPH_NATIVE_TARGET_METRICS
                if (native_selected) {
                    const uint32_t activation_end = native_metrics::Now();
                    native_metrics::RecordActivation(activation_begin, activation_end,
                        ultimate_mode.DiagnosticNativeGeneration(),
                        status == ProfileStore::Status::Ok || status == ProfileStore::Status::RecoveredPrevious,
                        status == ProfileStore::Status::RecoveredPrevious);
                }
#endif
                break;
            }
            if (mode_config.ultimate_profile_config > config.ultimate_profiles_count) {
                break;
            }
            ultimate_mode.SetConfig(
                mode_config,
                mode_config.ultimate_profile_config == 0
                    ? nullptr
                    : &config.ultimate_profiles[mode_config.ultimate_profile_config - 1]
            );
            set_mode(backend, &ultimate_mode);
            break;
        case MODE_FGC:
            fgc_mode.SetConfig(mode_config);
            set_mode(backend, &fgc_mode);
            break;
        case MODE_RIVALS_OF_AETHER:
            rivals_mode.SetConfig(mode_config);
            set_mode(backend, &rivals_mode);
            break;
        case MODE_RIVALS2:
            rivals2_mode.SetConfig(mode_config);
            set_mode(backend, &rivals2_mode);
            break;
        case MODE_KEYBOARD:
            if (backend->BackendId() != COMMS_BACKEND_DINPUT ||
                mode_config.keyboard_mode_config < 1 ||
                mode_config.keyboard_mode_config > config.keyboard_modes_count) {
                break;
            }
            keyboard_mode.SetConfig(
                mode_config,
                config.keyboard_modes[mode_config.keyboard_mode_config - 1]
            );
            set_mode(backend, &keyboard_mode);
            break;
        case MODE_CUSTOM:
            if (mode_config.custom_mode_config < 1 ||
                mode_config.custom_mode_config > config.custom_modes_count) {
                break;
            }
            custom_mode.SetConfig(
                mode_config,
                config.custom_modes[mode_config.custom_mode_config - 1]
            );
            set_mode(backend, &custom_mode);
            break;
        case MODE_64:
            s64_mode.SetConfig(mode_config);
            set_mode(backend, &s64_mode);
            break;
        case MODE_UNSPECIFIED:
        default:
            break;
    }
#endif
}

// TODO: Maybe remove this overload in favour of looking up the gamemode outside of here using a
// config_utils function.
void set_mode(CommunicationBackend *backend, GameModeId mode_id, Config &config) {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // A mode ID alone is never an Expanded destination.
    return;
#endif
    // In this overload we only know the mode id so we need to find a mode config that matches this
    // ID.
    for (size_t i = 0; i < config.game_mode_configs_count; i++) {
        GameModeConfig &mode = config.game_mode_configs[i];
        if (mode.mode_id == mode_id) {
            set_mode(backend, mode, config);
            return;
        }
    }
}

void select_mode(CommunicationBackend **backends, size_t backends_count, Config &config) {
    // TODO: Use a counter variable to only run the contents of this function every x iterations
    // rather than on every single poll.

    if (config.game_mode_configs_count > kModeActivationMaskCapacity ||
        backends == nullptr || backends_count == 0 || backends[0] == nullptr) {
        return;
    }

    InputState &inputs = backends[0]->GetInputs();

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // A held subset of the menu gesture must not request a reboot.
    if (inputs.mb1) {
        mode_chord_consumed = true;
        return;
    }
#else
    if constexpr (senscope::prototype::kEnableSenscopePrototypeManualSelection) {
        if (TrySelectSenscopePrototypeManualDebugMode(backends, backends_count, inputs)) {
            return;
        }
    }

#endif
    for (size_t i = 0; i < config.game_mode_configs_count; ++i) {
        if (all_buttons_held(inputs.buttons, mode_activation_masks[i])) {
            if (!mode_chord_consumed) {
                // Consume before I/O: a failed or uncertain publication cannot
                // cause a tight save loop while this chord remains held.
                mode_chord_consumed = true;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
                // The system menu detaches gameplay while it owns input.
                if (!backends[0]->CurrentGameMode()) return;
#endif
                if (destination_selector != nullptr)
                    destination_selector(backends[0]->BackendId(), i, config);
            }
            return;
        }
    }
    mode_chord_consumed = false;
}

void setup_mode_activation_bindings(const GameModeConfig *mode_configs, size_t mode_configs_count,
                                    uint64_t boot_buttons) {
    mode_chord_consumed = false;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    managed_chord_rows = 0;
    chord_rows = mode_configs_count <= kModeActivationMaskCapacity ? mode_configs_count : 0;
#endif
    // Build bit masks for checking for matching button holds.
    if (mode_configs_count > kModeActivationMaskCapacity) {
        return;
    }

    for (size_t i = 0; i < mode_configs_count; i++) {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        mode_activation_masks[i] = 0;
        if (!profile_selection::Prepared(i)) continue;
        // MB1 opens the system menu and enters BOOTSEL across reset.
        // Leave the stored binding intact, but never reboot on that button.
        bool reserved = false;
        for (size_t j = 0; j < mode_configs[i].activation_binding_count; ++j)
            if (mode_configs[i].activation_binding[j] == BTN_MB1) reserved = true;
        if (reserved) continue;
        if (mode_configs[i].activation_binding_count)
            managed_chord_rows |= uint32_t(1) << i;
#endif
        mode_activation_masks[i] = make_button_mask(
            mode_configs[i].activation_binding,
            mode_configs[i].activation_binding_count
        );
        // A chord carried across reset is already consumed. It must be fully
        // released before any destination can be requested again.
        if (all_buttons_held(boot_buttons, mode_activation_masks[i])) mode_chord_consumed = true;
    }
}
