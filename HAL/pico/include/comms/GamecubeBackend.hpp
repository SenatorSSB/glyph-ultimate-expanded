#ifndef _COMMS_GAMECUBEBACKEND_HPP
#define _COMMS_GAMECUBEBACKEND_HPP

#include "core/CommunicationBackend.hpp"

#include <GamecubeConsole.hpp>
#include <hardware/pio.h>

class GamecubeBackend : public CommunicationBackend {
  public:
    GamecubeBackend(
        InputState &inputs,
        InputSource **input_sources,
        size_t input_source_count,
        uint data_pin,
        PIO pio = pio0,
        int sm = -1,
        int offset = -1
    );
    CommunicationBackendId BackendId() override;
    void SendReport() override;
    bool SupportsRoutedGameplay() const override { return true; }
    uint32_t RoutedSession() const override { return 1; }
    int GetOffset();
    bool SelectionIdleAdmitted() const {
        return _gamecube.IsIdleAdmitted();
    }

  private:
    GamecubeConsole _gamecube;
    gc_report_t _report;
};

#endif
