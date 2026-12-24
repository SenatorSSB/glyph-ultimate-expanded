#ifndef _MODES_ULTIMATE_HPP
#define _MODES_ULTIMATE_HPP

#include "core/ControllerMode.hpp"
#include "core/state.hpp"
#include "modes/UltimateNativeProfile.hpp"

class Ultimate : public ControllerMode {
  public:
    Ultimate();
    void SetConfig(GameModeConfig &config, const UltimateProfile *profile, const ultimate_native::PreparedView *native = nullptr);
    enum class Engine : uint8_t { Legacy, NativeUnavailable, NativeAbi3 };
    Engine ActiveEngine() const { return _engine; }
    bool HasNativeEngine() const { return UsesRoutedStream(); }
    bool UsesRoutedStream() const override { return _engine == Engine::NativeAbi3; }
    void UpdateOutputs(const InputState &, OutputState &, CommunicationBackendId) override;
    void UpdateRoutedOutputs(const InputState &, OutputState &, RoutedGameplayStream &) override;
    uint32_t DiagnosticNativeGeneration() const override {
        return HasNativeEngine() && _native && _native->valid && _native->published &&
            ultimate_native::IsOwnedView(*_native) && _native_generation &&
            _native->generation == _native_generation ? _native_generation : 0;
    }
    uint32_t NativeGeneration() const { return _native_generation; }
    const ultimate_native::PreparedView *NativeView() const { return _native; }
    const UltimateProfile *SelectedProfile() const { return _profile; }

  private:
    // Config owns both this mode configuration and the selected profile.
    // Config replacement is not a hot-reload operation.
    const UltimateProfile *_profile = nullptr;

    const ultimate_native::PreparedView *_native = nullptr;
    Engine _engine = Engine::Legacy;
    uint32_t _native_generation = 0;
    uint32_t _routed_activation = 0;
    void UpdatePreprocessedOutputs(const ResolvedInputContext &, OutputState &, CommunicationBackendId) override;
    void UpdateDigitalOutputs(const InputState &inputs, OutputState &outputs) override;
    void UpdateAnalogOutputs(const InputState &inputs, OutputState &outputs, CommunicationBackendId backend_id) override;
};

#endif
