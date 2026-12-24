#ifndef _COMMS_XINPUTBACKEND_HPP
#define _COMMS_XINPUTBACKEND_HPP

#include "core/CommunicationBackend.hpp"
#include "comms/RoutedUsbSession.hpp"
#include "core/InputSource.hpp"
#include "stdlib.hpp"

#include <Adafruit_USBD_XInput.hpp>

class XInputBackend : public CommunicationBackend {
  public:
    XInputBackend(InputState &inputs, InputSource **input_sources, size_t input_source_count);
    CommunicationBackendId BackendId() override;
    void SendReport() override;
    uint32_t RoutedSession() const override { return routed_xinput_session(); }
    bool SupportsRoutedGameplay() const override { return true; }

  private:
    Adafruit_USBD_XInput _xinput;
    xinput_report_t _report = {};
};

#endif
