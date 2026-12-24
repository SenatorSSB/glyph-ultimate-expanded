#ifndef _COMMS_DINPUTBACKEND_HPP
#define _COMMS_DINPUTBACKEND_HPP

#include "core/CommunicationBackend.hpp"
#include "comms/RoutedUsbSession.hpp"
#include "core/InputSource.hpp"
#include "stdlib.hpp"

#include <TUGamepad.hpp>

class DInputBackend : public CommunicationBackend {
  public:
    DInputBackend(InputState &inputs, InputSource **input_sources, size_t input_source_count);
    ~DInputBackend();
    CommunicationBackendId BackendId() override;
    void SendReport() override;
    uint32_t RoutedSession() const override { return routed_usb_session(); }
    bool SupportsRoutedGameplay() const override { return true; }

  private:
    TUGamepad _gamepad;
};

#endif
