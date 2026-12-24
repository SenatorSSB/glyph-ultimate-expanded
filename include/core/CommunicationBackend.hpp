#ifndef _CORE_COMMUNICATIONBACKEND_HPP
#define _CORE_COMMUNICATIONBACKEND_HPP

#include "core/ControllerMode.hpp"
#include "core/InputSource.hpp"
#include "core/RoutedGameplayStream.hpp"
#include "state.hpp"

class CommunicationBackend {
  public:
    CommunicationBackend(
        InputState &inputs,
        InputSource **input_sources,
        size_t input_source_count
    );
    virtual ~CommunicationBackend(){};

    InputState &GetInputs();
    OutputState &GetOutputs();
    void ScanInputs();
    void ScanInputs(InputScanSpeed input_source_filter);

    virtual void UpdateOutputs();
    virtual CommunicationBackendId BackendId();
    virtual bool SupportsRoutedGameplay() const { return false; }
    virtual void SetGameMode(InputMode *gamemode);
    virtual InputMode *CurrentGameMode();
    const InputMode *ObservedGameMode() const { return _gamemode.load(std::memory_order_acquire); }

    virtual void SendReport() = 0;

  protected:
    InputState &_inputs;
    InputSource **_input_sources;
    size_t _input_source_count;

    OutputState _outputs;
    std::atomic<InputMode *> _gamemode{nullptr};
    // A new backend instance or SetGameMode call starts a new attachment.
    // A polling gap on the same powered GameCube adapter preserves this ID.
    virtual uint32_t RoutedSession() const { return 0; }
    void DiscardFailedGameplayFrame();

  private:
    RoutedGameplayStream _routed;
    // Keep the routed session and metrics frame off the ordinary path.
    __attribute__((noinline)) void UpdateAttachedRoutedOutputs(InputMode *mode);
    void ResetOutputs();
};

#endif
