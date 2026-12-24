#include "comms/XInputBackend.hpp"

#include "core/CommunicationBackend.hpp"
#include "core/state.hpp"
#include "core/NativeTargetMetrics.hpp"
#include "hardware/timer.h"
#if GLYPH_NATIVE_TARGET_METRICS
#include "hardware/structs/usb.h"
#include "hardware/sync.h"
#endif

#include <Adafruit_USBD_XInput.hpp>

XInputBackend::XInputBackend(
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count
)
    : CommunicationBackend(inputs, input_sources, input_source_count),
      _xinput() {
    Serial.end();
    _xinput.begin();
    Serial.begin(115200);

    TinyUSBDevice.setID(0x0738, 0x4726);
}

CommunicationBackendId XInputBackend::BackendId() {
    return COMMS_BACKEND_XINPUT;
}

void XInputBackend::SendReport() {
    //we get stalled if the computer doesn't like us
    //if we get stalled, the screen gets starved for inputs and we can't do shit
    //so we have a timeout
    absolute_time_t start_time = get_absolute_time();
    bool timeout = false;
    
    ScanInputs(InputScanSpeed::SLOW);
    ScanInputs(InputScanSpeed::MEDIUM);

    while (!_xinput.ready()) {
        if((get_absolute_time() - start_time)  > 1000 * 50) {
            timeout = true;
#if GLYPH_NATIVE_TARGET_METRICS
            if (RoutedSession()) {
                native_metrics::RecordEvent(tud_suspended() ? native_metrics::Event::Suspended
                                                            : native_metrics::Event::NotReady);
            }
#endif
            break;
        }
    }

    ScanInputs(InputScanSpeed::FAST);

#if GLYPH_NATIVE_TARGET_METRICS
    const uint32_t before = RoutedSession();
#endif
    UpdateOutputs();

    // Digital outputs
    _report.a = _outputs.a;
    _report.b = _outputs.b;
    _report.x = _outputs.x;
    _report.y = _outputs.y;
    _report.lb = _outputs.buttonL;
    _report.rb = _outputs.buttonR;
    _report.lt = _outputs.triggerLDigital ? 255 : _outputs.triggerLAnalog;
    _report.rt = _outputs.triggerRDigital ? 255 : _outputs.triggerRAnalog;
    _report.start = _outputs.start;
    _report.back = _outputs.select;
    _report.home = _outputs.home;
    _report.dpad_up = _outputs.dpadUp;
    _report.dpad_down = _outputs.dpadDown;
    _report.dpad_left = _outputs.dpadLeft;
    _report.dpad_right = _outputs.dpadRight;
    _report.ls = _outputs.leftStickClick;
    _report.rs = _outputs.rightStickClick;

    _report.lx = (_outputs.leftStickX - 128) * 65535 / 255 + 128;
    _report.ly = (_outputs.leftStickY - 128) * 65535 / 255 + 128;
    _report.rx = (_outputs.rightStickX - 128) * 65535 / 255 + 128;
    _report.ry = (_outputs.rightStickY - 128) * 65535 / 255 + 128;

#if GLYPH_NATIVE_TARGET_METRICS
    if (timeout) return;
    using native_metrics::Event;
    // The pinned XInput helper ignores both return values. Its first interface
    // uses EPIN after Serial.end(). The pinned descriptor test checks this.
    static_assert(EPIN==0x81 && TUD_XINPUT_DESC_LEN==39, "verify XInput IN descriptor");
    // On RP2040 the reset IRQ clears EP1 before the deferred task unmounts.
    // Core 0 owns USB. Protect only the final check and one 20-byte enqueue,
    // never the host wait, input processing, or diagnostic publication.
    const uint32_t saved = save_and_disable_interrupts();
    const uint32_t start = native_metrics::Now();
    const uint32_t session = RoutedSession();
    Event result = Event::ReadyChanged;
    if (session && session == before && _xinput.ready() &&
        (usb_dpram->ep_ctrl[0].in & EP_CTRL_ENABLE_BITS)) {
        if (!usbd_edpt_claim(TUD_OPT_RHPORT, EPIN)) {
            result = Event::ClaimFailed;
        } else {
            const bool queued = usbd_edpt_xfer(TUD_OPT_RHPORT, EPIN,
                                               reinterpret_cast<uint8_t *>(&_report), sizeof(_report));
            usbd_edpt_release(TUD_OPT_RHPORT, EPIN);
            result = queued ? Event::Submitted : Event::TransferFailed;
        }
    }
    const uint32_t span = native_metrics::Now() - start;
    restore_interrupts(saved);
    native_metrics::RecordSubmission(result, span);
#else
    if (!timeout) _xinput.sendReport(&_report);
#endif
}
