# v0.1.0-beta.1.1 · Glyph Mk6 · Beta 1, patch 1

- Install the matching Senscope first. [Update](docs/USAGE.md#which-file-fits) keeps existing Expanded profiles and settings. Fresh Install still resets the controller.
- Start large libraries with fewer reads. Allow more time for late USB hosts and GameCube receivers. Restart normally after using Configurator.
- Keep menu changes playable across interrupted saves. Retry interrupted uploads with the same set. Save overall brightness with MB4.
- Keep extreme Switch USB stick positions from reversing direction. Add L3 and R3 for USB and Reactive and Breathe button lighting.

# v0.1.0-beta.1 · Glyph Mk6

## For players

- [Fresh Install](docs/USAGE.md#which-file-fits) includes four editable Ultimate starters, one for each plate. It erases existing profiles and settings. Beta 1 has no in-place update or migration from stock firmware or earlier development versions.
- Keep up to 30 profiles in the order you choose. Set a different startup profile for each connection.
- [Senscope](https://github.com/SenatorSSB/senscope-app) uploads the entire list, even for one change. It checks the saved profiles, order and startup choices. After an interruption, [check the saved result](docs/USAGE.md#recovery) before retrying.
- Large sets take longer to load. Recheck overall brightness after entering Configurator. See [compatibility, measurements and known issues](docs/CAPABILITIES.md).

## For developers

- [ABI3](docs/architecture/ULTIMATE_NATIVE_ABI3.md) combines the inputs from held buttons and resolves opposing directions independently on all four stick axes. Offline compilers report byte budgets and hashes.
- [Complete-set transfers](docs/WHOLE_SET.md) replace individual profile edits on the device. Each package includes a mode row, native program, display plate, optional lighting and bounded authoring metadata. An interrupted transfer can restart with the same set when the original Config remains usable.
- Fresh Install aligns erase groups to flash sectors at the filesystem boundary. This addresses the stage 3 recovery failure seen on first boot in an earlier preview. The build also produces a program-only Update image for development.
- Diagnostics track XInput startup, USB backpressure, transfer failures, rejected native frames, heap use and allocation failures separately. Recovery asks the player to check USB on the host because local initialization cannot establish port visibility.

[Source changes and dates](NOTICES.md) · [Build and test](CONTRIBUTING.md)
