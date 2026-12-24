#ifndef _GLYPH_OVERRIDES_HPP
#define _GLYPH_OVERRIDES_HPP

#include "comms/B0XXInputViewer.hpp"
#include "comms/IntegratedDisplay.hpp"
#include "comms/NeoPixelBackend.hpp"
#include "core/config_utils.hpp"
#include "neopixel_definitions.hpp"
#include "stdlib.hpp"

#include <Wire.h>
#include <config.pb.h>

// clang-format off

const Config default_config = {
    // Factory generation appends each complete managed row with its own RGB.
    // No implicit gameplay, keyboard or lighting destination before admission.
    .communication_backend_configs_count = 8,
    .communication_backend_configs = {
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_XINPUT,
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_DINPUT,
            .activation_binding_count = 1,
            .activation_binding = { BTN_RF3 },
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_NINTENDO_SWITCH,
            .activation_binding_count = 1,
            .activation_binding = { BTN_RF2 },
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_GAMECUBE,
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_N64,
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_NES,
            .activation_binding_count = 1,
            .activation_binding = { BTN_LT1 },
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_SNES,
            .activation_binding_count = 1,
            .activation_binding = { BTN_LT2 },
        },
        CommunicationBackendConfig {
            .backend_id = COMMS_BACKEND_CONFIGURATOR,
            .activation_binding_count = 1,
            .activation_binding = { BTN_RT2 },
        }
    },
    .default_backend_config = 1,
    .default_usb_backend_config = 1,
    .rgb_brightness = 255,
};

// clang-format on

Config glyph_default_config() {
    // Only the validated, persisted Config can reach a gameplay backend.
    return default_config;
}

size_t init_secondary_backends_glyph(
    CommunicationBackend **&backends,
    CommunicationBackend *&primary_backend,
    CommunicationBackendId backend_id,
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count,
    Config &config,
    const Pinout &pinout
) {
    size_t backend_count = init_secondary_backends_default(
        backends,
        primary_backend,
        backend_id,
        inputs,
        input_sources,
        input_source_count,
        config,
        pinout
    );

    return backend_count;
}

#endif
