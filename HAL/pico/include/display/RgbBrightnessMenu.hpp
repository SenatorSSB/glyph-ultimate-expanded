#ifndef _DISPLAY_RGBBRIGHTNESSMENU_HPP
#define _DISPLAY_RGBBRIGHTNESSMENU_HPP

#include "display/DisplayMode.hpp"

class RgbBrightnessMenu : public DisplayMode {
  public:
    RgbBrightnessMenu(Config &config);
    DisplayModeId GetId();
    void HandleControls(
        IntegratedDisplay *instance,
        const DisplayControls &controls,
        Button button
    );
    void UpdateDisplay(IntegratedDisplay *instance, Adafruit_GFX &display);

  private:
    Config &_config;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    enum class SaveState : uint8_t { Idle, Saving, Saved, Failed };
    SaveState _save = SaveState::Idle;
#endif
};

#endif