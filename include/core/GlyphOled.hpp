#pragma once

#include <Wire.h>
#include "hardware/gpio.h"
#include "pico/time.h"

namespace glyph_oled {

// Only the Mk6 OLED is attached to these lines. Before selecting I2C1,
// release both pins and let pull-ups raise them. Never drive either high.
inline bool ReleaseClock() {
    gpio_set_dir(OLED_SCL, GPIO_IN);
    for (unsigned i = 0; i < 20; ++i) {
        busy_wait_us(5);
        if (gpio_get(OLED_SCL)) {
            // Allow a full high phase even if the pull-up took several
            // polls to reach high. A drop here also invalidates a STOP.
            busy_wait_us(5);
            return gpio_get(OLED_SCL);
        }
    }
    return false;
}

inline bool IdleBus() {
    gpio_init(OLED_SDA);
    gpio_init(OLED_SCL);
    gpio_pull_up(OLED_SDA);
    gpio_pull_up(OLED_SCL);
    if (!ReleaseClock()) return false;
    if (gpio_get(OLED_SDA)) return true;

    // Bus clear after interrupted transfers, UM10204 §3.1.16
    // https://www.nxp.com/docs/en/user-guide/UM10204.pdf#page=19
    // gpio_init has cleared both output latches. Output means low.
    for (unsigned i = 0; i < 9; ++i) {
        gpio_set_dir(OLED_SCL, GPIO_OUT);
        busy_wait_us(5);
        if (!ReleaseClock()) return false;
        if (!gpio_get(OLED_SDA)) continue;

        // Finish with a STOP. Release SDA even if SCL never rises.
        gpio_set_dir(OLED_SCL, GPIO_OUT);
        busy_wait_us(5);
        gpio_set_dir(OLED_SDA, GPIO_OUT);
        busy_wait_us(5);
        const bool high = ReleaseClock();
        gpio_set_dir(OLED_SDA, GPIO_IN);
        busy_wait_us(5);
        return high && gpio_get(OLED_SCL) && gpio_get(OLED_SDA);
    }
    return false;
}

// SSD1306 ignores endTransmission and only reports buffer allocation.
// Keep the first error for this boot and skip all remaining chunks, including
// the driver's repeated address setup. 0x80/0x81 are local, 1..5 are Wire.
class Bus final : public TwoWire {
  public:
    Bus() : TwoWire(i2c1, OLED_SDA, OLED_SCL) {}
    bool Start() {
        if (!Ok()) return false;
        if (!IdleBus()) {
            error_ = 0x80;
            return false;
        }
        // A 32-byte packet at the driver's 400 kHz takes under 1 ms.
        setTimeout(25, false);
        setClock(1'000'000UL);
        begin();
        return true;
    }
    void CheckAllocation(bool allocated) {
        if (!allocated && Ok()) error_ = 0x81;
    }
    bool Ok() const { return error_ == 0; }
    uint8_t Error() const { return error_; }

    void setClock(uint32_t hz) override {
        if (Ok()) TwoWire::setClock(hz);
    }
    void beginTransmission(uint8_t address) override {
        if (Ok()) TwoWire::beginTransmission(address);
    }
    uint8_t endTransmission() override { return endTransmission(true); }
    uint8_t endTransmission(bool stop) override {
        if (Ok()) error_ = TwoWire::endTransmission(stop);
        return error_;
    }

  private:
    uint8_t error_ = 0;
};

} // namespace glyph_oled
