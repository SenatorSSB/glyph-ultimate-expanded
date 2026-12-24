#pragma once

#include <cstdint>

// Zero means that no configured USB gameplay session can accept a frame.
uint32_t routed_usb_session();
// Ignore the provisional CDC mount until the final gamepad is configured.
void mark_final_xinput_attach();
uint32_t routed_xinput_session();
