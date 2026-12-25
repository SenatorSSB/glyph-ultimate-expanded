#include "comms/backend_init.hpp"

#include "comms/B0XXInputViewer.hpp"
#include "comms/ConfiguratorBackend.hpp"
#include "comms/DInputBackend.hpp"
#include "comms/GamecubeBackend.hpp"
#include "comms/N64Backend.hpp"
#include "comms/NesBackend.hpp"
#include "comms/NintendoSwitchBackend.hpp"
#include "comms/SnesBackend.hpp"
#include "comms/XInputBackend.hpp"
#include "core/CommunicationBackend.hpp"
#include "core/config_utils.hpp"
#include "core/config_usb_default_validation.hpp"
#include "core/mode_selection.hpp"
#include "core/ModeSelectionTransaction.hpp"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
#include "core/ProfileSelection.hpp"
#endif
#include "core/pinout.hpp"

#include "core/Persistence.hpp"

#include <TUGamepad.hpp>
#include <TUKeyboard.hpp>
#include <config.pb.h>

namespace {
struct BackendInputs {
    CommunicationBackend ***backends;InputState *inputs;InputSource **sources;size_t count;Config *config;const Pinout *pinout;
    backend_config_selector_t selector;usb_backend_getter_t usb;detect_console_t detect;secondary_backend_initializer_t secondary;primary_backend_initializer_t primary;
};
struct BackendPhase {BackendInputs inputs;CommunicationBackend *primary;CommunicationBackendId backend_id;uint8_t default_mode;bool failed;} backend_phase{};
struct BackendPhaseReset {~BackendPhaseReset(){backend_phase={};}};
enum class BackendAction {Refused,Ready,Save};
__attribute__((noinline)) BackendAction PrepareBackendPhase() {
    auto &backends=*backend_phase.inputs.backends;auto &inputs=*backend_phase.inputs.inputs;
    auto *input_sources=backend_phase.inputs.sources;const size_t input_source_count=backend_phase.inputs.count;
    auto &config=*backend_phase.inputs.config;const auto &pinout=*backend_phase.inputs.pinout;
    const auto get_backend_config=backend_phase.inputs.selector;const auto get_usb_backend_config=backend_phase.inputs.usb;
    const auto detect_console=backend_phase.inputs.detect;const auto init_secondary_backends=backend_phase.inputs.secondary;
    const auto init_primary_backend=backend_phase.inputs.primary;

    // Reject an invalid required USB selection before selectors, initializers,
    // console detection, descriptors, or persistence can observe it.
    if (!is_valid_usb_default_index(config)) {
        return BackendAction::Refused;
    }

    // Make sure required function pointers are not null.
    if (get_backend_config == nullptr || get_usb_backend_config == nullptr ||
        init_primary_backend == nullptr || detect_console == nullptr) {
        return BackendAction::Refused;
    }

    CommunicationBackendConfig backend_config=CommunicationBackendConfig_init_zero;
    const bool committed_destination = consume_committed_mode_destination(
        watchdog_hw->scratch, watchdog_caused_reboot(), config, backend_config);
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    const auto previous_usb = config.default_usb_backend_config;
#endif
    if (!committed_destination) get_backend_config(backend_config, inputs, config);

    // A backend-only menu selection may have changed the USB route.
    if (!is_valid_usb_default_index(config)) {
        return BackendAction::Refused;
    }

    auto &primary_backend=backend_phase.primary;primary_backend=nullptr;

    auto &failed_to_detect=backend_phase.failed;failed_to_detect=false;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // A committed selection or explicit Configurator request is complete.
    // Only an unbound startup needs to wait for a receiver.
    if (backend_config.backend_id == COMMS_BACKEND_UNSPECIFIED) {
#else
    const bool has_watchdog_override =
        committed_destination ||
        (watchdog_caused_reboot() && (watchdog_hw->scratch[0] > 0 || watchdog_hw->scratch[1] > 0));

    /* If no match found for button hold, use console/USB detection to select backend instead. */
    if (backend_config.backend_id == COMMS_BACKEND_UNSPECIFIED || (has_watchdog_override && !committed_destination)) {
#endif
        /* Must check default USB backend here and initialize it before console detection, so that
         * we can respond correctly to device descriptor requests from host. */
        CommunicationBackendConfig usb_backend_config = CommunicationBackendConfig_init_zero;
        get_usb_backend_config(usb_backend_config, config);
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        // An older interrupted menu boot could have saved Configurator as
        // the USB default. Use the factory USB route for this boot only.
        if (!profile_selection::IsUsb(usb_backend_config.backend_id))
            usb_backend_config = backend_config_from_id(COMMS_BACKEND_XINPUT,
                config.communication_backend_configs,config.communication_backend_configs_count);
#endif
        init_primary_backend(
            primary_backend,
            usb_backend_config.backend_id,
            inputs,
            input_sources,
            input_source_count,
            config,
            pinout
        );
        CommunicationBackendId detected_backend_id = COMMS_BACKEND_UNSPECIFIED;

        detected_backend_id = detect_console(pinout);

        if (detected_backend_id == COMMS_BACKEND_XINPUT || 
            detected_backend_id == COMMS_BACKEND_DINPUT ||
            detected_backend_id == COMMS_BACKEND_NINTENDO_SWITCH ||
            detected_backend_id == COMMS_BACKEND_CONFIGURATOR) {
            backend_config = usb_backend_config;
        } else {
            backend_config = backend_config_from_id(
                detected_backend_id,
                config.communication_backend_configs,
                config.communication_backend_configs_count
            );
        }
        if(detected_backend_id == COMMS_BACKEND_UNSPECIFIED) {
            failed_to_detect = true;
        }
    }
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // Keep the initialized USB object neutral while the display offers Retry.
    // An absent receiver must never construct an SNES backend.
    if (failed_to_detect) {
        backend_phase.backend_id=COMMS_BACKEND_UNSPECIFIED;
        backend_phase.default_mode=0;
        return BackendAction::Ready;
    }
#else
    if (has_watchdog_override && watchdog_hw->scratch[0] > 0) failed_to_detect = false;
#endif

    init_primary_backend(
        primary_backend,
        backend_config.backend_id,
        inputs,
        input_sources,
        input_source_count,
        config,
        pinout
    );

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if (config.default_usb_backend_config != previous_usb) {
        backend_phase.backend_id=backend_config.backend_id;
        backend_phase.default_mode=backend_config.default_mode_config;
        return BackendAction::Save;
    }
#else
    // A checked chord transaction already saved its exact destination. The
    // one-shot scratch target only defeats held startup backend chords and
    // console autodetection; it is never an additional Config writer.
    if (has_watchdog_override && !committed_destination) {
        // Check watchdog SCRATCH0 register for temporarily set backend config index.
        uint8_t temp_backend_index = watchdog_hw->scratch[0];
        uint8_t temp_gamemode_index = watchdog_hw->scratch[1];

        if(temp_gamemode_index > 0) {
            for(size_t i = 0; i < config.communication_backend_configs_count; i++) {
                auto conf = config.communication_backend_configs[i];
                if(conf.backend_id == backend_config.backend_id) {
                    config.communication_backend_configs[i].default_mode_config = temp_gamemode_index;
                    backend_config.default_mode_config = temp_gamemode_index;
                }
            }
         }

        if(backend_config.backend_id != COMMS_BACKEND_CONFIGURATOR) {
            if(temp_backend_index > 0 || temp_gamemode_index > 0) {
                backend_phase.backend_id=backend_config.backend_id;backend_phase.default_mode=backend_config.default_mode_config;
                return BackendAction::Save;
            }
        }

    }

#endif
    backend_phase.backend_id=backend_config.backend_id;backend_phase.default_mode=backend_config.default_mode_config;
    return BackendAction::Ready;
}
__attribute__((noinline)) size_t FinishBackendPhase() {
    auto &backends=*backend_phase.inputs.backends;auto &inputs=*backend_phase.inputs.inputs;
    auto *input_sources=backend_phase.inputs.sources;const size_t input_source_count=backend_phase.inputs.count;
    auto &config=*backend_phase.inputs.config;const auto &pinout=*backend_phase.inputs.pinout;
    const auto get_backend_config=backend_phase.inputs.selector;const auto get_usb_backend_config=backend_phase.inputs.usb;
    const auto detect_console=backend_phase.inputs.detect;const auto init_secondary_backends=backend_phase.inputs.secondary;
    const auto init_primary_backend=backend_phase.inputs.primary;
    auto &primary_backend=backend_phase.primary;const bool failed_to_detect=backend_phase.failed;
    size_t backend_count = 1;
    if (init_secondary_backends != nullptr) {
        backend_count = init_secondary_backends(
            backends,
            primary_backend,
            backend_phase.backend_id,
            inputs,
            input_sources,
            input_source_count,
            config,
            pinout
        );
    }

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // No implicit substitute. With no valid default the backend stays neutral
    // and the independent display/menu core can request an explicit selection.
    profile_selection::Prepare(config, profile_store, backend_phase.backend_id);
    if (backend_count && backend_phase.default_mode &&
        backend_phase.default_mode <= config.game_mode_configs_count) {
        auto &row = config.game_mode_configs[backend_phase.default_mode - 1];
        set_mode(backends[0], row, config); // B0XX viewer observes raw inputs only
    }
#else
    if (backend_phase.default_mode > 0) {
        GameModeConfig &mode_config =
            config.game_mode_configs[backend_phase.default_mode - 1];
        for (size_t i = 0; i < backend_count; i++) {
            set_mode(backends[i], mode_config, config);
        }
    }


#endif
    if(failed_to_detect) return 0;

    return backend_count;
}
}
size_t initialize_backends(
    CommunicationBackend **&backends,
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count,
    Config &config,
    const Pinout &pinout,
    backend_config_selector_t get_backend_config,
    usb_backend_getter_t get_usb_backend_config,
    detect_console_t detect_console,
    secondary_backend_initializer_t init_secondary_backends,
    primary_backend_initializer_t init_primary_backend
) {
    backend_phase={};BackendPhaseReset reset;
    backend_phase.inputs={&backends,&inputs,input_sources,input_source_count,&config,&pinout,get_backend_config,get_usb_backend_config,detect_console,init_secondary_backends,init_primary_backend};
    const auto action=PrepareBackendPhase();
    if(action==BackendAction::Refused)return 0;
    if(action==BackendAction::Save)persistence.SaveConfig(config);
    return FinishBackendPhase();
}

void init_primary_backend(
    CommunicationBackend *&primary_backend,
    CommunicationBackendId backend_id,
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count,
    Config &config,
    const Pinout &pinout
) {
    switch (backend_id) {
        case COMMS_BACKEND_DINPUT:
            if (primary_backend == nullptr) {
                TUGamepad::registerDescriptor();
                TUKeyboard::registerDescriptor();
                primary_backend = new DInputBackend(inputs, input_sources, input_source_count);
            }
            break;
        case COMMS_BACKEND_NINTENDO_SWITCH:
            if (primary_backend == nullptr) {
                NintendoSwitchBackend::RegisterDescriptor();
                primary_backend =
                    new NintendoSwitchBackend(inputs, input_sources, input_source_count);
            }
            break;
        case COMMS_BACKEND_XINPUT:
            if (primary_backend == nullptr) {
                primary_backend = new XInputBackend(inputs, input_sources, input_source_count);
            }
            break;
        case COMMS_BACKEND_GAMECUBE:
            delete primary_backend;
            primary_backend =
                new GamecubeBackend(inputs, input_sources, input_source_count, pinout.joybus_data);
            break;
        case COMMS_BACKEND_N64:
            delete primary_backend;
            primary_backend =
                new N64Backend(inputs, input_sources, input_source_count, pinout.joybus_data);
            break;
        case COMMS_BACKEND_NES:
            delete primary_backend;
            primary_backend = new NesBackend(
                inputs,
                input_sources,
                input_source_count,
                pinout.nes_data,
                pinout.nes_clock,
                pinout.nes_latch
            );
            break;
        case COMMS_BACKEND_UNSPECIFIED:
        case COMMS_BACKEND_SNES:
            delete primary_backend;
            primary_backend = new SnesBackend(
                inputs,
                input_sources,
                input_source_count,
                pinout.nes_data,
                pinout.nes_clock,
                pinout.nes_latch
            );
            break;
        case COMMS_BACKEND_CONFIGURATOR:
        default:
            delete primary_backend;
            Serial.begin(115200);
            primary_backend =
                new ConfiguratorBackend(inputs, input_sources, input_source_count, config, Serial);
    }
}

size_t init_secondary_backends(
    CommunicationBackend **&backends,
    CommunicationBackend *&primary_backend,
    CommunicationBackendId backend_id,
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count,
    Config &config,
    const Pinout &pinout
) {
    size_t backend_count = 0;

    switch (backend_id) {
        case COMMS_BACKEND_DINPUT:
        case COMMS_BACKEND_XINPUT:
            backend_count = 2;
            backends = new CommunicationBackend *[backend_count] {
                primary_backend, new B0XXInputViewer(inputs, input_sources, input_source_count)
            };
            break;
        default:
            backend_count = 1;
            backends = new CommunicationBackend *[backend_count] { primary_backend };
    }

    return backend_count;
}

// clang-format off

/* Default is to first check button holds for a matching comms backend config. */
backend_config_selector_t get_backend_config_default = [](
    CommunicationBackendConfig &backend_config,
    const InputState &inputs,
    Config &config
) {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if (!profile_selection::ConsumeBackendRequest(watchdog_hw->scratch,watchdog_caused_reboot(),
                                                   config,backend_config))
        backend_config = backend_config_from_buttons(inputs,config.communication_backend_configs,
                                                      config.communication_backend_configs_count);
#else
    bool has_watchdog_override =
        watchdog_caused_reboot() && (watchdog_hw->scratch[0] > 0 || watchdog_hw->scratch[1] > 0);
    if(!has_watchdog_override) {
        backend_config = backend_config_from_buttons(
            inputs,
            config.communication_backend_configs,
            config.communication_backend_configs_count
        );
    }
    if (has_watchdog_override && backend_config.backend_id == COMMS_BACKEND_UNSPECIFIED) {
        // Check watchdog SCRATCH0 register for temporarily set backend config index.
        uint8_t temp_backend_index = watchdog_hw->scratch[0];
        if (temp_backend_index > 0 &&
            temp_backend_index <= config.communication_backend_configs_count) {
            backend_config = config.communication_backend_configs[temp_backend_index - 1];
            if(backend_config.backend_id == COMMS_BACKEND_DINPUT ||
                backend_config.backend_id == COMMS_BACKEND_XINPUT ||
                backend_config.backend_id == COMMS_BACKEND_NINTENDO_SWITCH ||
                backend_config.backend_id == COMMS_BACKEND_CONFIGURATOR) {
                config.default_usb_backend_config = temp_backend_index;
            } else {
                config.default_backend_config = temp_backend_index;
            }
            //return;
        }
    }
#endif
};

/* Default is to get default USB backend from config. */
usb_backend_getter_t get_usb_backend_config_default = [](
    CommunicationBackendConfig &backend_config,
    const Config &config
) {
    if (config.default_usb_backend_config > 0 &&
        config.default_usb_backend_config <= config.communication_backend_configs_count) {
        backend_config =
            config.communication_backend_configs[config.default_usb_backend_config - 1];
    }
};

// clang-format on

primary_backend_initializer_t init_primary_backend_default = &init_primary_backend;
secondary_backend_initializer_t init_secondary_backends_default = &init_secondary_backends;
