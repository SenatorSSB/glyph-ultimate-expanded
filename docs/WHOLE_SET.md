# Whole-set transfer

Senscope and its CLI use the same complete upload. The browser uses Web Serial.
The CLI owns the port directly. Release the port before switching clients.
See [player instructions](USAGE.md) and [identity](runtime_config/identity.md).

## Download

[Command 10](runtime_config/identity.md#expanded-command-10-extension)
identifies the service. Require a fresh correlation token, backend 8 and
the matching capability flags. This build returns `02 03 05 01 07 00`.
The original Beta 1 returns `02 03 05 01 01 00` and stores Breathe and
Reactive colours without displaying them.
Check the entire set for L3/R3 before BEGIN, including retries. Beta 1 rejects
even unused bundles with either click. Status 2 selects the normal sequence
below. For status 3, follow [recovery](#interruption). A version string
alone cannot establish compatibility.

1. Read STATUS over command 9, ProfileStore protocol 2. Capture the store
   incarnation, generation, Config CRC and transaction token high-water mark.
2. Request Config with command 3. Command 4 carries the response. The
   [dispatcher](../HAL/pico/src/comms/ConfiguratorBackend.cpp) rejects
   host writes of raw Config. Check the incarnation and CRC against STATUS.
3. Use command 9 LIST to read up to eight entries per page. Check unique IDs
   and the Config row count. Sort by display rank.
4. Request each [rich READ](../include/core/RichProfileReadWire.hpp) through
   command 9 with the incarnation, generation, Config CRC, ID and revision.
   Reconstruct and recompile each ABI3 profile,
   including its stored labels. Keep the original editable source separately.
5. Read STATUS again. Reject inconsistent state at any step, including a
   change in the transaction token high-water mark between the two STATUS reads.

Senscope derives its snapshot version from the Config digest, ordered
directory and transaction token high-water mark. After a replacement this
last field is the content token plus the profile count. Names, slots and
settings alone cannot detect a change to the compiled programs or labels.

## Replace

Keep one exclusive serial session. Every decoded record starts with a command
byte. Use COBS with a trailing zero. Integer fields are little endian. Do not
pipeline requests. Recheck the starting snapshot before sending BEGIN.
Earlier per-item mutations and raw Config writes are disabled.

The [command 11 decoder](../HAL/pico/src/comms/WholeSet.inc) uses
these offsets in the decoded request, including the command byte.

| Bytes | Field |
| --- | --- |
| 0 | Command 11 (`0b`) |
| 1–3 | `47 53 01` |
| 4 | Operation u8 |
| 5–12 | Set token u64 |
| 13 | Position u8 |
| 14 onward | Operation payload, then SHA-256 of the 13-byte header and payload (exclude byte 0) |

| Operation | Position | Payload |
| --- | --- | --- |
| 1 BEGIN | Profile count 1–30 | Retry flag u8, current incarnation u32, generation u32, Config CRC32 u32, four startup slots u8 |
| 2 ITEM | Zero-based index | Canonical [PackageBody v2](PROFILE_SYSTEM.md#representations), up to 4,865 bytes. Display rank equals index. |
| 3 FINISH | Profile count | Empty |

Normal BEGIN sets retry to 0 and uses all three current guards. The decoded
request lengths are 63 bytes for BEGIN, at most 4,911 for ITEM and 46 for FINISH.
Startup slots are one-based, in DInput, XInput, GameCube and Switch order.
Zero means no saved default. Each nonzero slot must support that connection.
The externally visible list is the order of the items. Each slot is sent once,
even for a one-profile edit. No slot 31 or temporary free slot is needed.

Compute SHA-256 over count (u8), four startup slots and, for each item in
order, its byte length (u16) followed by its exact bytes. Take the first eight
digest bytes as a little-endian integer, mask to 62 bits and add one. This
token correlates a restart with a set. It is not authentication. Store the
intended set locally before BEGIN. Never infer success from the token or
FINISH alone. Download the result, recompile and compare the entire set
including order and defaults.

## Replies

The normal reply is 15 decoded bytes. Bytes 0–13 must match the request.
Byte 14 uses the [internal ProfileStore status](../include/core/ProfileStore.hpp).
Success is **0** for command 11 and **1** for a command 9
[protobuf response](../schema/haybox/config.proto). Never share a success
test across these commands.

- Advance only after a matching reply with status 0. Status 4 indicates a
  conflict. Status 5 means [WholeSpace](../HAL/pico/src/core/ProfileStoreWholeSet.inc)
  failed. Check free space, filesystem geometry and unexpected files.
- A malformed frame can produce command 5 (`CMD_ERROR`) instead of a
  command 11 acknowledgement. During an active transfer the dispatcher
  rejects commands other than 10 and 11.
- On refusal, timeout or mismatched response, end the transfer and reconnect
  to inspect the saved state. Do not send the next ITEM or resume at a
  previously acknowledged position.

## Interruption

[ProfileStore](../HAL/pico/src/core/ProfileStoreWholeSet.inc) stages and
verifies the marker in `/whole-set.stage`, then renames it to
`/whole-set.pending` before replacing any records. A cut before the rename
leaves the previous set playable. Once replacement starts, a cut can require
an exact retry. The original Config stays in place until the writer replaces
it with the verified new Config in one rename. There is no library rollback.

FINISH checks the complete snapshot before removing the marker. If power
fails after Config replacement, startup can accept the new set with the
marker still present. Both roots, control, rows, lighting and native records
must validate together. The successor incarnation, generation, count,
transaction token and original Config digest must match the marker.
Startup performs no cleanup writes. A later upload replaces the stale marker.

If the final reply was lost, a matching complete readback resolves the upload.
In recovery, restart the exact same set from the first item using retry flag
1 and three zero guards. The device checks the interrupted token, count,
defaults, original Config and storage eligibility before permitting the retry.
A missing original Config or unusable storage may require manual Fresh
Install. Keep the requested set and firmware identity unchanged on retry.

## Test without hardware

After building the Mk6, run `python3 tools/test_public.py`. The factory
suite drives the production packet decoder and save path on simulated
LittleFS. It exercises full replacement, malformed data, interruptions,
restart, stale versions, retired commands and recovery. No serial port or
controller is needed. Hardware timing and physical recovery are separate tests.
