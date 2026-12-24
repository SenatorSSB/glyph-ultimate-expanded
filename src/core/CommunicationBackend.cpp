#include "core/CommunicationBackend.hpp"

#include "core/ControllerMode.hpp"
#include "core/InputSource.hpp"
#include "core/NativeTargetMetrics.hpp"
#include "core/state.hpp"

#include <config.pb.h>

CommunicationBackend::CommunicationBackend(
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count
)
    : _inputs(inputs) {
    _gamemode = nullptr;
    _input_sources = input_sources;
    _input_source_count = input_source_count;
}

InputState &CommunicationBackend::GetInputs() {
    return _inputs;
}

OutputState &CommunicationBackend::GetOutputs() {
    return _outputs;
}

void CommunicationBackend::ScanInputs() {
    for (size_t i = 0; i < _input_source_count; i++) {
        _input_sources[i]->UpdateInputs(_inputs);
        _inputs.counter++;
    }
}

void CommunicationBackend::ScanInputs(InputScanSpeed input_source_filter) {
    for (size_t i = 0; i < _input_source_count; i++) {
        InputSource *input_source = _input_sources[i];
        if (input_source->ScanSpeed() == input_source_filter) {
            input_source->UpdateInputs(_inputs);
        }
        _inputs.counter++;
    }
}

void CommunicationBackend::ResetOutputs() {
    _outputs = OutputState();
}

void CommunicationBackend::UpdateOutputs() {
    InputMode *mode = _gamemode.load(std::memory_order_acquire);
    if (!mode || !mode->UsesRoutedStream()) {
        DiscardFailedGameplayFrame();
        if (mode) mode->UpdateOutputs(_inputs, _outputs, BackendId());
        return;
    }

    UpdateAttachedRoutedOutputs(mode);
}

void CommunicationBackend::UpdateAttachedRoutedOutputs(InputMode *mode) {
    // Only the audited gameplay receivers advance a routed stream. Display,
    // physical input viewer and LED readers never evaluate a routed frame.
    const uint32_t session = RoutedSession();
#if GLYPH_NATIVE_TARGET_METRICS
    const bool xinput = BackendId() == COMMS_BACKEND_XINPUT;
    const bool admitted = !xinput || native_metrics::ObserveSession(session);
#endif
    if (!session) {
        _routed.Retire();
        ResetOutputs();
#if GLYPH_NATIVE_TARGET_METRICS
        if (admitted && SupportsRoutedGameplay()) {
            const uint32_t end = native_metrics::Now();
            native_metrics::RecordFrame(end, end, 0, 0);
        }
#endif
        return;
    }
#if GLYPH_NATIVE_TARGET_METRICS
    const uint32_t begin = native_metrics::Now();
    const uint32_t generation = mode->DiagnosticNativeGeneration();
#endif
    if (_routed.attachment_changed.load(std::memory_order_acquire)) {
        _routed.attachment_changed.store(false, std::memory_order_release);
        _routed.Retire();
    }
    if (_routed.session != session) {
        _routed.Retire();
        _routed.session = session;
    }
    mode->UpdateRoutedOutputs(_inputs, _outputs, _routed);
    const bool session_changed = RoutedSession() != session;
#if GLYPH_NATIVE_TARGET_METRICS
    const bool rejected = !_routed.activation;
#endif
    if (_routed.attachment_changed.load(std::memory_order_acquire) ||
        _gamemode.load(std::memory_order_acquire) != mode || session_changed) {
        _routed.Retire();
        ResetOutputs();
    }
#if GLYPH_NATIVE_TARGET_METRICS
    const uint32_t end = native_metrics::Now();
    const uint32_t after = mode->DiagnosticNativeGeneration();
    if (xinput && session_changed) native_metrics::RecordEvent(native_metrics::Event::SessionLost);
    if (rejected || generation != after || (!_routed.activation && !session_changed))
        native_metrics::RecordEvent(native_metrics::Event::NativeRejected);
    // A generation mismatch carries its own refusal reason. A same-generation
    // refusal (including a changed receiver session) uses the zero pair.
    if (_routed.activation || generation != after) native_metrics::RecordFrame(begin, end, generation, after);
    else native_metrics::RecordFrame(begin, end, 0, 0);
#endif
}

void CommunicationBackend::DiscardFailedGameplayFrame() {
    if (_routed.activation) {
        _routed.Retire();
        ResetOutputs();
    }
}

CommunicationBackendId CommunicationBackend::BackendId() {
    return COMMS_BACKEND_UNSPECIFIED;
}

void CommunicationBackend::SetGameMode(InputMode *gamemode) {
    _gamemode.store(gamemode, std::memory_order_release);
    _routed.attachment_changed.store(true, std::memory_order_release);
}

InputMode *CommunicationBackend::CurrentGameMode() {
    return _gamemode.load(std::memory_order_acquire);
}
