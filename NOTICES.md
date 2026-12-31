# Notice of modifications

SenatorSSB and contributors modified the [Limit Labs Glyph firmware](https://github.com/LimitLabs/FW-Glyph/tree/1.0.7),
which builds on [HayBox](https://github.com/JonnyHaystack/HayBox) by
JonnyHaystack and contributors. This project is an unofficial derivative.
Original authorship, notices and copyright remain with the respective contributors.

## Dated changes

| Date | Changed work |
| --- | --- |
| 2026-05-23 through 2026-11-17 | Added Ultimate input processing and tables, native profiles, configuration and storage safeguards, package support, status display and USB selection changes. |
| 2026-10-12 through 2026-12-06 | Modified the vendored HayBox schema and options for profile and storage operations. Added package definitions and options, including managed defaults and ordering. |
| 2026-10-22 through 2026-10-23 | Modified the bundled Joybus library for poll admission, PIO activity tracking and invalid poll recovery. Retained the PIO source and generated instructions. |
| 2026-11-20 | Added bounded authoring metadata storage and readback. |
| 2026-11-30 through 2026-12-01 | Added routed stick evaluation and Ultimate ABI3 support. |
| 2026-12-06 | Added guarded saving of managed defaults and complete managed order. |
| 2026-12-13 | Prepared the community beta source package, documentation and dependency notices. |
| 2026-12-14 | Added the four managed Ultimate starters, compatible blank-storage initialization, recovery safeguards and paired Mk6 build tools. Reserved the full core 0 scratch bank for its stack and extended the retained scan. |
| 2026-12-15 | Aligned Fresh Install block groups with RP2040 flash sectors and added programming regressions. |
| 2026-12-15 | Separated USB transport diagnostics from frame processing, changed the recovery screen and added heap telemetry for the Mk6. |
| 2026-12-21 | Replaced individual Configurator profile writes with full-set streaming, validation, interruption recovery and paired host tests. |
| 2026-12-22 | Removed the retired native engine and associated tools. The beta uses Ultimate ABI3 profiles only. |
| 2026-12-25 through 2026-12-26 | Revised startup, receiver detection, Configurator recovery, menu saves and Switch axis limits. Added L3/R3, Reactive and Breathe lighting and paired upgrade checks. |
| 2026-12-31 | Updated the Mk6 image packager to accept Beta 1 patch numbers. |

The modified firmware is licensed under the [GNU General Public License, version 3](LICENSE).
The [Glyph license](config/glyph/LICENSE) and
[component notices](THIRD_PARTY_NOTICES.md) accompany it. Individual components
retain their own notices and terms. The software comes without warranty to the
extent permitted by applicable law. These dates describe source changes.
They do not certify controller operation or installation safety.
