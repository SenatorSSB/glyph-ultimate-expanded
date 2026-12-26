# For developers · Glyph Ultimate Expanded

The Mk6 runs compiled Ultimate profiles. Senscope owns the editor, game data
and choice of stick positions. Glyph checks the compiled bytes against the
installed settings, evaluates each input sample and sends a controller report.
See the [runtime architecture](docs/ARCHITECTURE.md) for the path from
startup to the receiver report.

| Change area | Implementation notes | Regression checks |
| --- | --- | --- |
| Input behavior | [Input evaluation](#input-evaluation) | Replay a sequence of presses, overlaps and releases |
| Profile format | [Byte limits](#byte-limits) | Check RAM, record size and the complete 30-profile Config separately |
| Upload, startup or profile selection | [Saving and selecting profiles](#saving-and-selecting-profiles) | Test a full replacement, interruption, restart and readback |
| The build, drivers or dependencies | [RAM and stack](#ram-and-stack) · [Flash and installation](#flash-and-installation) | Inspect the linked image and verify the Fresh installer |

Use the [build instructions](CONTRIBUTING.md#build-and-test) and
[tested connections and known issues](docs/CAPABILITIES.md). Beta 1 targets
**Mk6, Update and Fresh Install with ABI3**. Other modes and message types in the source
do not establish support for another firmware or a migration path.

## RAM and stack

These are reference numbers for the [Beta 1 firmware](docs/CAPABILITIES.md)
with build ID `7565af2`. The two tightest margins
come from different calculations.

| Resource | Beta 1 | How to interpret it |
| --- | ---: | --- |
| Static RAM, including the vector table | 199,236 bytes | **396 bytes** below the project's 199,632-byte ceiling |
| Heap address range | 62,908 bytes | From `__end__` to `__StackLimit`. The allocator can already be using part of it. |
| Core 0 stack | 4,096 bytes reserved | 2,048-byte review threshold. The deepest paths reviewed came within **32 bytes** of it. |
| Core 1 stack | 2,048 bytes reserved | 1,152-byte review budget for the modeled call chain |

The [ABI3 budgets](docs/architecture/ULTIMATE_NATIVE_ABI3.md#lifecycle-and-qualification)
are deliberately tighter than the physical reservations. PlatformIO reported
199,044 bytes of RAM. Counting from `0x20000000` includes the 192 bytes before
`__data_start__` and any alignment gaps. Here `__end__` was `0x20030a44`
and `__StackLimit` was `0x20040000`. The latter marks the end of the main
RAM bank. The two stacks occupy separate scratch memory.

The linked image has **three 31,584-byte Config objects**. They hold the [live settings](config/glyph/common/src/config.cpp),
the [decoded settings](HAL/pico/src/core/Persistence.cpp) and the
[pending write](include/core/ConfigWriteCandidate.hpp). Adding 132 bytes to
each would consume the full 396-byte margin in this build. Nanopb reserves repeated
fields up to the counts in [config.options](schema/haybox/config.options)
even when the player has just one profile. Check the linked sizes after a
schema change. Keep Config objects and profile-sized arrays off the stack.

### Why the first filesystem write matters

Opening the marker stage and removing an old file during retry can both
trigger LittleFS orphan repair and directory compaction. Each reviewed path
used an estimated 1,608 bytes of foreground stack. Adding an illustrative
408-byte interrupt allowance gave 2,016 bytes on core 0. A new local buffer,
logging call or inlining decision can spend the remaining margin.

Keep decoding and hashing separate from deep storage calls. In
[the receiver](HAL/pico/src/comms/WholeSet.inc), `PrepareSetStep` returns
before the write. In [the store](HAL/pico/src/core/ProfileStoreWholeSet.inc),
`WholeBodyLease` borrows the readback buffer and releases it before file I/O.
The receive frame, scratch objects and file handles have specific lifetimes.
An asynchronous callback or second writer could overwrite a live object.

On one XInput boot the stack scans reached 1,680 bytes on core 0 and 468 on
core 1. The allocator reported a peak arena of 9,660 bytes. These observations
cannot bound other boots, writes or menu selection. The call-chain estimate
also excludes unexamined paths and interrupt combinations. When interpreting
[stack scans](HAL/pico/src/core/NativeTargetMetrics.cpp), preserve the
[32-byte exclusion](HAL/pico/src/core/NativeTargetMetricsEntry.S) at the bottom
of each stack. Check [heap status](HAL/pico/src/core/NativeHeap.cpp) for a
busy allocator, invalid sample or failed allocation before using the numbers.

### Inspect your build

Build a clean, committed checkout with `pio run -e glyph_mk6`. The
[build hook](builder_scripts/native_target_metrics.py) embeds the commit
and rejects uncommitted changes. Put the PlatformIO ARM toolchain's
`bin` directory on your PATH, then run from the repository root.

```sh
build=.pio/build/glyph_mk6
arm-none-eabi-nm -n "$build/firmware.elf" | grep -E ' (__data_start__|__end__|__Stack|__flash_binary_)'
arm-none-eabi-nm -C -S --size-sort --radix=d "$build/firmware.elf" | tail -25
arm-none-eabi-objdump -dC "$build/firmware.elf" > "$build/disassembly.txt"
find "$build" -name '*.su'
```

Subtract `0x20000000` from `__end__` for static RAM. Compare the map and
largest symbols with your baseline. Stack usage files describe individual
functions. Follow the actual linked calls, including callbacks, compiler
clones and nested Nanopb fields. For example, trace `BeginWholeSet` through
`CheckedStorage::Open`, `lfs_fs_deorphan`, directory compaction and the flash
program callback. Include interrupt cost separately. A clean
`-Wstack-usage=1024` build can still exceed the call-chain budget.

## Byte limits

Measure each [profile representation](docs/PROFILE_SYSTEM.md#representations) after encoding.
The [wire rules](include/core/PackageRequestWire.hpp) and
[storage constants](include/core/PackageStorageFormat.hpp) serve different purposes.

| Representation | Limit | Common mistake |
| --- | ---: | --- |
| ABI3 native program | 3,336 bytes | The [section maxima](docs/architecture/ULTIMATE_NATIVE_ABI3.md#native-bytes) cannot all fit at once. |
| Wrapped UltimateProfile | 3,341 bytes | Include the schema and protobuf overhead. |
| [Authoring labels](include/core/AuthoringManifest.hpp) | 371 bytes | With 28 labels, the header and lengths leave 338 UTF-8 bytes of text. Each label takes 1–64 bytes. |
| Stored record | 3,840 bytes | A 128-byte header + 3,341 + 371 leaves **zero bytes** for another field. |
| One upload ITEM's PackageBody | 4,865 bytes | Includes the mode row and optional lighting. Framing adds more bytes. |
| Serialized managed Config body | 32,504 bytes | Eight blocks of 4,064 usable bytes minus the 8-byte file header. One more byte needs a ninth block. |

The conservative Config calculation is `30 × (425 + 614) + 314 = 31,484`
bytes for mode rows, RGB rows and shared settings. That leaves 1,020 bytes
under the body limit. Recalculate with maximum-width encoded values,
including colors, remaps and counters. Check the paired Senscope reader,
serial framing and [persistence checks](HAL/pico/src/core/Persistence.cpp)
at both sides of the limit.

The directory can describe 64 entries but Config has **30** mode rows
and 30 RGB rows. The [editable row checks](HAL/pico/src/core/ProfileStorePackage.inc)
require a matching package and row name, valid plate and one to four distinct
supported routes. The smaller [row field](schema/haybox/package.options)
limits a name to **17 UTF-8 bytes**, even though the outer field allows 32.
Test a multibyte name and a profile without RGB.

## Saving and selecting profiles

1. Follow the [identity handshake](docs/runtime_config/identity.md#expanded-command-10-extension)
   and [whole-set protocol](docs/WHOLE_SET.md). Both clients own the serial
   port exclusively while connected. Command 9 permits reads. Command 11
   replaces the entire list. Older mutation types still appear in the schemas.
   The [dispatcher](HAL/pico/src/comms/ConfiguratorBackend.cpp) rejects them.
2. Before BEGIN, retain the intended set and check the current snapshot.
   [WholeSpace](HAL/pico/src/core/ProfileStoreWholeSet.inc) checks the file
   names, [geometry](src/core/PackageStorageFormat.cpp) and free bytes.
   It requires `(count + 39) × 4,096` bytes, or **282,624 free bytes** for
   30 items, before crediting any deletions. A stray file can block admission.
3. BEGIN verifies a 64-byte pending marker before replacing records. ITEM
   positions and display ranks start at zero. Saved route defaults start
   at one, with zero meaning unset. Each replacement creates a new store
   incarnation and assigns IDs by position. A reused ID or identical name
   cannot establish that the same program is still installed.
4. FINISH publishes both directory copies, control and Config, checks the
   combined state and removes the marker. Download and compare the entire
   result, including order, labels, lighting and defaults. A lost final reply
   can follow a successful save. On restart a remaining marker requires
   either a verified matching successor or recovery. Retry the exact set
   from the first item when allowed. If the original
   Config or storage is unusable, [Fresh recovery](docs/USAGE.md#recovery)
   erases settings. There is no rollback guarantee.

Menu changes use a separate `/settings.stage`. Only after verifying the
staged bytes can the writer retire an old factory receipt and replace
`/config-v2.bin` in one LittleFS rename. A leftover stage never supplies
startup settings. The next menu save or complete upload can discard it.
See [interruption and restart](docs/WHOLE_SET.md#interruption) for the
separate upload sequence.

For on-controller selection, the display on core 1 posts a request. Core 0
checks the [row and route binding](src/core/profile_selection.cpp) and
[saves against the loaded generation](include/core/ProfileSelection.hpp).
Preserve the GameCube idle check in [the main loop](config/glyph/common/src/config.cpp).
Keep storage reads off the display core. Test the saved choice after a cold
restart on each affected connection.

**MB4** in the brightness menu posts the level through the same single
request slot. Core 0 reloads the durable Config, changes only `rgb_brightness`
and checks the saved generation. The display core previews levels in RAM.
No save runs while scrolling. Flash writes can pause reports, so keep the
save explicit and outside gameplay.

## Startup validation

For managed profiles, [BeginManagedBoot](HAL/pico/src/core/ProfileStore.cpp)
runs the [receipt check](HAL/pico/src/core/ProfileStorePackage.inc) before
releasing the directory validation workspace. A mismatch between the loaded
Config digest and the current file enters recovery. A later
receipt check, menu save or upload makes its own observation. Keep Config
reuse within one read-only classification of the same file and enforce the
caller's size limit. The store timing now includes the managed receipt check.

[Scan](src/core/PackageNamespaceClassifier.cpp) reads every file, including
unknown files, and keeps the header from the first chunk. Only a whole set
with exactly the expected filenames in order can skip the second membership
walk. Every profile still needs its own record, hash and native validation.
Count lighting references separately for the current and prior Config.
The [factory tests](tools/fixtures/glyph_package_v1/transaction/factory.py)
exercise the full library, a mismatched live Config and a late read failure.

For timing comparisons, restore the same LittleFS image before each boot.
Uploading the same library again can change directory layout and the number
of flash reads. Keep the receiver's response time fixed and record storage
validation separately from receiver detection and the first gameplay report.

## Receiver startup

[Backend selection](HAL/pico/src/comms/backend_init.cpp) consumes a checked
profile destination or a one-use menu request before testing held buttons.
Configurator leaves the USB default intact. Saved NES and SNES bindings do
not select a backend on Mk6. Keep the physical RT2 shortcut independent of
the profile's C-stick mapping.

With no shortcut, initialize the configured USB device before probing the
receiver. After 500 ms of USB settling, [the boot detector](include/comms/BootJoybusDetection.hpp)
checks USB between GameCube windows of ten 10 ms receive attempts. The first
successful detection ends the search. On silence, allow 13 windows and
continue until timer uptime reaches 2.6 seconds if startup was short.
The cap of 26 windows bounds retries even when noise consumes attempts
early. With no receiver, a short boot can spend up to about 0.8 seconds
longer looking before showing **Retry**. None of these waits belong in
gameplay. [Configurator](HAL/pico/include/comms/CoordinatedCdcStream.hpp)
services TinyUSB while waiting for configuration and checks FIFO occupancy
under the existing USB mutex before reading.

## Input evaluation

Trace [the backend](src/core/CommunicationBackend.cpp) into
[`Ultimate::UpdateRoutedOutputs`](src/modes/Ultimate.cpp) and the
[bundle evaluator](src/modes/UltimateBundleEvaluator.inc). Calling
`UpdateOutputs` directly for a routed profile produces neutral output.
The attached stream owns the history of the four stick axes. A rebind
starts fresh. Changing a modifier while held preserves that history.

Follow the [frame contract](docs/architecture/ULTIMATE_NATIVE_ABI3.md#frame-contract)
when testing overlapping assignments. An override replaces the entire
contribution from its input. Two buttons
can both contribute Right. Press the second while holding the first, release
the first, then release the second. Right should stay held until the final
release. Repeat with Left held under Last and Last No Reactivation, using
the [chronological fixtures](tools/fixtures/ultimate_abi3/README.md).
Keep generic SOCD pairs empty for ABI3. The native axis policies handle
conflicts after contributions are combined.

### Switch USB coordinates

[Switch report encoding](HAL/pico/include/comms/NintendoSwitchBackend.hpp)
scales each signed offset by 5/4 with integer arithmetic. X starts at 128
and Y at 127 with the sign reversed. Clamp the final report to 0–255 before
narrowing. For example, X +103 sends 255. Larger values on that axis can
share the same endpoint. Keep the profile offsets intact for other receivers.
[The axis tests](tools/test_glyph_axes.py) cover all 256 inputs on all four
channels. This establishes the report bytes, not the game's conversion.

### Lighting

For lighting changes, exercise a long gap between reports at maximum speed.
At 13 ms and speed 255 the hue increment can reach 265.2. The
[renderer](HAL/pico/include/comms/NeoPixelBackend.hpp) truncates to a wide
integer before wrapping to a byte. A direct float-to-byte conversion here
previously overflowed. Test switching from a fully lit profile to sparse
and empty lighting as well as overall brightness persistence.

## Flash and installation

The program partition spans 1,568,768 bytes. PlatformIO reported 650,336
bytes of flash for beta 1. The actual BIN spanned 662,368 bytes including
layout gaps. The 512 KiB filesystem starts at `0x1017f000` and ends before
the reserved sector at `0x101ff000`.

Use [the installer wrapper](tools/firmware_pair.py). The boot ROM groups
16 UF2 blocks per erase. Jumping to filesystem addresses mid-group risks
erasing already programmed pages. The wrapper pads to a sector boundary.
Its upstream tool caps the **padded input UF2** at 2,000,000 bytes. With
256 payload bytes per 512-byte block and whole sectors, that permits
244 sectors or **999,424 BIN bytes** even when the linker has room left.
The final Fresh file includes the reset pages and can be larger.

## Regression checks

- After building, run `python3 tools/test_public.py` with assertions enabled.
  The [target checks](tools/fixtures/ultimate_abi3/target_checks.py) replay
  chronological samples and reject malformed programs. The
  [factory suite](tools/fixtures/glyph_package_v1/transaction/factory.py)
  regenerates the embedded files, simulates interrupted factory setup and
  tests 30-over-30 replacement, a stale snapshot and interrupted upload retry.
- For installer or layout changes, follow [the image build steps](CONTRIBUTING.md#reproduce-the-two-mk6-images)
  and run [the image tests](tools/test_pair.py). For each compatible release include both
  files and checksums. Put Update first and label Fresh Install as destructive.
  Keep the original Beta 1 file and release unchanged.
- For changes affecting real hardware, record the exact commit, tested UF2 kind and SHA-256,
  plate, receiver and results. Compare small and full libraries. Time startup,
  profile switching, entering Configurator and verified upload separately.
  A simulated filesystem cannot reproduce USB timing or prove physical recovery.
