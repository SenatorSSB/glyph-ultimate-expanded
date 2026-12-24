# Third-party notices

See the [dated modifications](NOTICES.md), [GNU GPL version 3](LICENSE) and
[Glyph GPLv3 text](config/glyph/LICENSE). The
[official Glyph firmware](https://github.com/LimitLabs/FW-Glyph/blob/1.0.7/README.md)
and [HayBox](https://github.com/JonnyHaystack/HayBox) declare GPL version 3.
HayBox copyright and license statements, including Jonathan Haylett's notices
in the configuration and persistence code, remain in source.

## Bundled source and graphics

- The Glyph configuration and graphics derive from Limit Labs and contributors.
  Its upstream metadata names GregTurbo/Haybox-Glyph revision `05a7d2b`.
  The original button icons, splash artwork and remap/update graphics remain
  attributed to their respective creators. No endorsement is implied.
- The [Picopixel font](config/glyph/common/include/display/Picopixel.h) by
  Sebastian Weber matches the Adafruit GFX 1.12.6 header.
  Keep the [GFX license](licenses/Adafruit-GFX.txt) with this source.
- The [4×7 fixed font](config/glyph/common/include/display/Font4x7Fixed.h)
  credits Rob Jennings. Its bitmap and glyph values match
  [GFX_fonts](https://github.com/robjen/GFX_fonts/blob/ee11f76e97073b11aa339c41e32de4c684ddf20d/GFX_fonts/Font4x7Fixed.h).
  The file and credit are unchanged from Limit Labs FW-Glyph 1.0.7.
  No separate font grant is asserted.
- The [vendored Joybus library](lib/glyph-joybus-pio/LICENSE) derives from
  [GregTurbo/joybus-pio](https://github.com/GregTurbo/joybus-pio/tree/f2f59c0aee07aea58cdd03616439bc3c6a8cbd8a).
  It carries LGPL version 3. Keep the local changes described in
  [the modification notice](NOTICES.md) with its source.
- MIT notices accompany [TUGamepad.hpp](lib/TUCompositeHID/include/TUGamepad.hpp),
  [TUGamepad.cpp](lib/TUCompositeHID/src/TUGamepad.cpp) and
  [the TinyUSB configuration](HAL/pico/include/tusb_config_pico.h).
- [HayBox schema](schema/haybox/config.proto) and
  [options](schema/haybox/config.options) derive from
  [GregTurbo/HayBox-proto](https://github.com/GregTurbo/HayBox-proto/blob/db4e2f68b5c4ddd407e7c11050a920c4b4ec54c8/library.json),
  whose package declares GPL-3.0-only. The build uses the tracked, modified
  definitions and [package schema](schema/haybox/package.proto).
  [JonnyHaystack/HayBox-proto](https://github.com/JonnyHaystack/HayBox-proto/blob/5b2bb5d2c2a212647d5aaef7d5dc794be5197ecb/library.json)
  also declares GPL-3.0-only. The Glyph environment ignores that library.

## Mk6 build dependencies

[PlatformIO](platformio.ini) and the [Glyph environments](config/glyph/env.ini)
specify selectors. The notices below cover inspected versions. Tags, ranges
and transitive dependencies may resolve differently. A source build fetches
external components. This list alone does not supply their source for a
precompiled firmware distribution.

| Component | Inspected selector or version | Terms and notices |
| --- | --- | --- |
| Raspberry Pi PlatformIO platform | maxgerhardt fork, 5e87ae34 | [Apache 2.0](licenses/platform-raspberrypi.txt) |
| Arduino-Pico including Wire | 3.6.3 | [LGPL 2.1 text](licenses/Arduino-Pico.txt), Wire declares 2.1 or later |
| Pico SDK | 1.5.1 | [BSD 3-clause](licenses/Pico-SDK.txt) |
| LittleFS | 2.5.1 | [BSD 3-clause](licenses/LittleFS.txt) |
| TinyUSB and Adafruit TinyUSB Arduino | SDK and Arduino-Pico submodules | MIT [TinyUSB](licenses/TinyUSB.txt) and [Adafruit](licenses/Adafruit-TinyUSB.txt) |
| Adafruit TinyUSB XInput | 4b5617b | [MIT](licenses/Adafruit-TinyUSB-XInput.txt) |
| Adafruit GFX | 1.12.6 | BSD 2-clause [package](licenses/Adafruit-GFX.txt) and [source](licenses/Adafruit-GFX-source.txt) |
| Adafruit SSD1306 | 2.5.16, 2.5.17 and 2.5.18 | [BSD 3-clause](licenses/Adafruit-SSD1306.txt) |
| Adafruit BusIO | 1.17.4 | [MIT](licenses/Adafruit-BusIO.txt) |
| Nanopb | 0.4.9.1 and 0.4.9.3 | [Zlib](licenses/Nanopb.txt) |
| nanopb-arduino | tag v1.1.1, package reports 1.1.0 | [MIT](licenses/nanopb-arduino.txt) |
| arduino-nunchuk | v1.0.1 | [BSD 3-clause](licenses/arduino-nunchuk.txt) |
| nes-pio | 422f16f | [LGPL 3](licenses/nes-pio.txt) |
| FastLED | 6daa782 | [MIT](licenses/FastLED.txt) |
| PacketIO | 0.3.0 | [MIT](licenses/PacketIO.txt) |
| CRC32 | 2.0.1 | [MIT](licenses/CRC32.txt) |
| PCF8575 | 0.2.5 | [MIT](licenses/PCF8575.txt) |

The other PlatformIO declarations include AVR tooling and libraries for
different targets. Their presence does not indicate support for those targets.
Keep individual notices with any reused fixture or component. CRC32 source
also credits Copyright (c) 2013 Christopher Baker. When redistributing the
Adafruit SSD1306 library, retain the original author and license text from
the source, header and README, along with the original splash header.
The build flag disabling that splash at runtime does not remove those notices.

## Reset postprocessor and linked components

The five unmodified files in [glyph-nuker](third_party/glyph-nuker/build.zig)
are from [GregTurbo's source](https://github.com/GregTurbo/glyph-nuker/tree/b583d53ea71347f2721d40bf3b55933190bdc87a).
The [official distribution](https://github.com/LimitLabs/FW-Glyph/tree/9a78c7eeec87527b68644573e4c29fbdfb543239)
contains the Linux executable under its project-level GPLv3 declaration.
The standalone source has no separate license declaration. Its verified
reproduction with Zig 0.15.2 on Linux amd64 used a baseline CPU and
`zig build -Dtarget=x86_64-linux -Doptimize=ReleaseSmall`. SHA-256 was
`8c488005c1ae7676518a0f8e048ff7d2fb51b71b743fdb785aeed3d8cf9f56ae`.
This establishes a reproducible recipe. The original build invocation is
unknown. This project ships source for local processing only.

Retain the [Newlib terms](licenses/linked/COPYING.NEWLIB),
[GCC terms](licenses/linked/COPYING3) and [exception](licenses/linked/COPYING.RUNTIME),
[ESP8266SdFat](licenses/linked/ESP8266SdFat-MIT.txt), [uzlib](licenses/linked/uzlib.txt)
and the source headers in licenses/linked/headers alongside the corresponding
sources. The Pico SDK double-precision shim has an upstream
[corrected header](https://github.com/raspberrypi/pico-sdk/commit/73e719691dc10f817e89244d2256fd5fd4dbadda).
Keep the [correction](licenses/linked/corrected-header.txt) alongside the
original. See the [maintainer explanation](https://github.com/raspberrypi/pico-sdk/issues/1748#issuecomment-2194952934).
