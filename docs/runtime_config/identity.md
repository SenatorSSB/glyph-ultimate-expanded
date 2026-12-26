# Runtime identity v1

The Mk6 accepts the same 16-byte request in two sessions. The transport and
the meaning of the response depend on the session.

| Session | Transport | What the response identifies |
| --- | --- | --- |
| Configurator or recovery | Command 10 inside a COBS packet | Current service mode and supported [whole-set protocol](../WHOLE_SET.md) |
| XInput gameplay | Fixed records on USB CDC | Current primary evaluator and, when available, the active persisted profile |

Use **Configurator** to check upload compatibility. A gameplay query cannot
start a transfer. Entering Configurator changes the session, so command 10
cannot attest which profile was active in an earlier gameplay session.

## Record layout

Offsets are zero-based and exclude the command byte and COBS framing.
Integers are unsigned and little-endian. See the [wire codec](../../include/core/RuntimeIdentityWire.hpp).

| Bytes | Request | Response |
| --- | --- | --- |
| 0–3 | `a5 47 52 49` | Same magic |
| 4 | Version `01` | Version `01` |
| 5 | Kind `01` | Kind `02` |
| 6–7 | Length `10 00` | Length `48 00` |
| 8–15 | Nonzero u64 correlation token | Echoed token |
| 16 | — | Status |
| 17 | — | Primary backend |
| 18–23 | — | Session-specific context, defined below |
| 24–27 | — | Store incarnation |
| 28–31 | — | Active profile ID |
| 32–35 | — | Latched revision |
| 36–39 | — | Profile schema version |
| 40–71 | — | Profile digest |

Only status 0 carries persistent identity. Bytes 24–71 are zero for every
other status. Check magic, version, kind, exact length and token before
interpreting the response. A token correlates one exchange and cannot
identify a boot or authenticate a firmware build.

## Expanded command 10 extension

The [Configurator handler](../../HAL/pico/src/comms/ConfiguratorBackend.cpp)
sets backend 8 and status 2 (normal) or 3 (recovery). Require bytes 18–23
to match the supported contract in both cases. This firmware sends `02 03 05 01 07 00`.
Beta 1 sends `02 03 05 01 01 00`.

| Offset | Meaning | Required value |
| --- | --- | --- |
| 18 | Expanded contract | 2 |
| 19 | Ultimate ABI | 3 |
| 20 | Management protocol | 5 |
| 21 | Whole-set envelope version | 1 |
| 22–23 | Capability flags | 7 (bit 0 whole-set replacement, bit 1 L3/R3, bit 2 Breathe and Reactive) |

Check the complete marker before BEGIN. Accept flags 1 for the original
profile set, 3 for stick clicks and 7 for stick clicks and animated key
colours. Reject other combinations. A client must block click bundles on
flags 1 before writing any slot. All versions can store animation IDs 2
and 3. Warn when the firmware cannot display them and preserve the data
on backup and recovery.
The original Beta 1 client requires flags 1 and will refuse this firmware.

A recovery response permits only [a restricted restart of the interrupted set](../WHOLE_SET.md#interruption).
It does not establish that the saved Config or storage can support the retry.

## XInput gameplay

The [observer](../../include/core/RuntimeIdentity.hpp) derives the one-based
Config row (bytes 18–19, zero if unavailable) and requested profile ID
(bytes 20–23) from the actual mode's Config pointer. These fields describe
the request context. Use the active ID and revision at bytes 28–35 to
identify what is running.

| Status | Meaning | Status | Meaning |
| ---: | --- | ---: | --- |
| 0 | Persisted | 7 | Embedded legacy |
| 1 | No primary | 8 | Store unavailable |
| 2 | Configurator | 9 | Object mismatch |
| 3 | Recovery | 10 | Context unavailable |
| 4 | No mode | 11 | Digest failure |
| 5 | Non-Ultimate | 12 | Snapshot unavailable |
| 6 | Source fallback | | |

The status codes cover the shared wire vocabulary. The XInput service runs
only with XInput as the primary backend. Core 0 observes the current mode,
profile and native generation, then checks them again after encoding.
A change during observation yields status 12. A successful response describes
that sample only.

### Stream handling

[Core 0](../../config/glyph/common/src/config.cpp) polls the [CDC service](../../include/core/RuntimeIdentityService.hpp)
after sending all backend reports. Each poll consumes up to 32 bytes and
handles at most one valid identity request. Partial requests expire after
250 ms. Invalid magic, version, kind, length or a zero token cannot produce
a valid reply. The service admits a response only when the FIFO has space
for all 72 bytes plus a 32-byte viewer reserve. There is no retry queue.

Keep one request outstanding. Distinguish the 25-byte viewer records from
identity records. Builds with native target metrics enabled also share
the CDC reader with [diagnostic requests](../../include/core/NativeTargetMetrics.hpp).
An admitted identity request takes precedence. Treat a short, ambiguous,
duplicate, mismatched or timed-out reply as an unavailable observation.

### Digest

[PayloadDigest](../../include/core/RuntimeProfileDigest.hpp) computes SHA-256
over the ASCII domain `Glyph.RuntimeIdentity.UltimateProfile.v1` including
its trailing NUL, followed by the Nanopb encoding of the selected
`UltimateProfile`. The stream has a 4,096-byte cap. The encoding excludes
native padding, unknown fields, record headers, Config and directory metadata.
Use the matching schema, options and Nanopb descriptor to reproduce it.
The compiler's [body and wrapper hashes](../../tools/fixtures/ultimate_abi3/README.md)
use different inputs.
