# Compatibility and known issues

**Beta 1, patch 1 (v0.1.0-beta.1.1) is for the Glyph Mk6 and Super Smash Bros. Ultimate.** Use [Senscope v0.1.0-beta.1.1](https://github.com/SenatorSSB/senscope-app/releases) to edit profiles. The official Limit Labs Configurator, stock firmware and older development builds use different formats. [Back up before switching](USAGE.md#which-file-fits).

## Choose a connection

| What you want to do | Connection |
| --- | --- |
| Play on the original Nintendo Switch through an adapter | GameCube. Senscope’s Ultimate maps and move searches use GameCube adapter data. |
| Play on the original Nintendo Switch with a USB cable | Switch USB. You can edit and test button combinations in Senscope. The move maps still use GameCube adapter data. |
| Play on a computer | XInput or DInput, depending on the game and operating system. |
| Transfer profiles from a computer | USB in **Connect to Configurator** mode. Use the Senscope launcher with Chrome or the [profile CLI](https://github.com/SenatorSSB/senscope-app/blob/main/tools/profile/README.md#connect-directly-to-glyph). |

You can keep **1–30 profiles** on Glyph. Fresh Install includes four editable starters. Everything, Platform Fighter, FGC and Split FGC describe the physical plates. All four starters are for Ultimate. Each connection can have its own [startup profile](USAGE.md#choose-a-profile-on-glyph).

## Known limits

- **Large libraries take longer.** Startup, profile switching, connecting and transfers can slow down. Export the complete set and keep just your regular profiles on Glyph for a faster start.
- **Button lighting.** In this update, save overall brightness with [MB4](USAGE.md#save-brightness). The original Beta 1 can lose brightness changes and leaves Breathe and Reactive dark.
- **Stick clicks.** [L3 and R3](USAGE.md#stick-clicks) work on USB. GameCube ignores them. Use the updated Senscope before installing the firmware update.
- **Interrupted uploads can leave Glyph unable to play.** Keep the recovery copy. [Check what was saved](USAGE.md#recovery) before retrying.

## Identify Beta 1

Open **About** on Glyph. The original Beta 1 shows `7565af2`. For an update, check the build ID listed with the UF2. When reporting a problem, include that number, your plate and how you connected.

## Hardware coverage

The original Beta 1 was tested on a Glyph Mk6 with the Everything plate, using Mac XInput, direct USB on the original Switch and a GameCube adapter on the original Switch. Other plates, Switch 2, DInput, keyboard, Nunchuk and physical interruption during uploads remain unverified. See [mode selection](../src/core/mode_selection.cpp) and [input handling](../src/core/InputMode.cpp) for the available connections.
