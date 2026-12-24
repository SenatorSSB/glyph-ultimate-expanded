#ifndef _CORE_INPUTMODE_HPP
#define _CORE_INPUTMODE_HPP

#include "socd.hpp"
#include "state.hpp"

#include <config.pb.h>

struct RoutedGameplayStream;

class InputMode {
  public:
    InputMode();
    GameModeConfig *GetConfig();
    const GameModeConfig *ConfigPointer() const { return _config; }
    void SetConfig(GameModeConfig &config);
    virtual void UpdateOutputs(const InputState &inputs, OutputState &outputs, CommunicationBackendId backend_id) = 0;
    virtual uint32_t DiagnosticNativeGeneration() const { return 0; }
    virtual bool UsesRoutedStream() const { return false; }
    virtual void UpdateRoutedOutputs(const InputState &, OutputState &outputs, RoutedGameplayStream &) {
        outputs = {};
    }

  protected:
    GameModeConfig *_config = nullptr;

    virtual void HandleSocd(InputState &inputs);
    virtual void HandleRemap(const InputState &original_inputs, InputState &remapped_inputs);

  private:
    socd::SocdState _socd_states[4] = {};
    uint8_t _axis_policies[4] = {};
};

#endif
