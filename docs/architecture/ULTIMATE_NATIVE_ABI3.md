# Ultimate contribution bundles and native ABI 3

ABI3 is the sole supported native Ultimate profile format. A schema-5
`UltimateProfile` stores its native body in field 8. The Config row requires
engine marker 1, the matching preprocessing fingerprint and an empty SOCD
pair list. See [profile representations](../PROFILE_SYSTEM.md#representations)
for the difference between the standalone wrapper and an upload ITEM.

## Frame contract

[Ultimate::UpdateRoutedOutputs](../../src/modes/Ultimate.cpp) supplies the
input snapshot and attached stream to the [bundle evaluator](../../src/modes/UltimateBundleEvaluator.inc).
The table follows one sample. LS and RS denote the left and right sticks.

| Stage | Selection and output |
| --- | --- |
| Preprocessing | Apply the first matching static remap. Predicates can read constants, original or remapped bits and earlier predicates. MB1 and its remapped contribution are unavailable. |
| Button groups | For each held original input, select its first matching override or the base bundle. An override replaces the entire bundle. The same input can also gate a different group. |
| Aggregation | OR the selected digital masks, modifier masks and stick cardinal masks independently. Two inputs contributing the same direction produce one logical hold. |
| Axis policies | Step LS X, LS Y, RS X and RS Y independently using each axis's two aggregate cardinal bits and its previous state. |
| Digital outputs | Emit ordinary buttons independently. Digital stick flags and optional LS-to-D-pad projection use cleaned cardinals. |
| Coordinates | Each stick selects the eligible effect with the lowest priority number. Both sticks see the same modifier set. A nine-point effect indexes its own asset using the two selected signs. A fixed effect supplies an absolute point after cleaning. |
| Triggers and finalization | Each trigger takes the first matching rule, or zero. The Nunchuk processing step follows coordinate selection. Recheck ownership and generation before committing axis history. |

A direction changes state only when its aggregate presence changes.
Transferring a direction between two held inputs without a sampled gap
preserves the hold. **Last** and **Last No Reactivation (NR)** keep a
simultaneous initial conflict neutral until one side releases. A later
single press wins an overlap. NR locks out the losing direction until it
disappears for a sampled frame, including through layer reassignment.

In the [sparse fixture](../../tools/fixtures/ultimate_abi3/sparse.json),
the mixed RS effect takes X from LS and Y from RS. Raw coordinates in this
example are specific to its asset.

| Cleaned LS X | Cleaned RS Y | Numpad slot | RS bytes (X, Y) |
| --- | --- | ---: | --- |
| Right | Up | 9 | (161, 165) |
| Neutral | Up | 8 | (128, 165) |
| Right | Neutral | 6 | (161, 128) |

## Native bytes

All u16 fields are little-endian. Counts, ordinals and raw coordinates occupy one byte unless specified. The compiler canonicalizes the bundle pool and each coordinate pool by unsigned lexicographic byte order with duplicates collapsed. Modifier declarations are one-based ordinals. A role without any effect occupies no coordinate or effect bytes.

| Offset | Value |
| --- | --- |
| 0–9 | `GNP5`, u16 encoding 3, u16 ABI 3, u16 body length |
| 10–18 | Predicate, group, override, bundle, modifier, nine-point asset, fixed asset, coordinate effect and trigger rule counts |
| 19 | D-pad bits 0 project clean LS, 1 enable selective LS bypass, 2 suppress LS digital while gated |
| 20–23 | LS-X, LS-Y, RS-X, RS-Y policies, respectively |
| 24–27 | u16 total tokens, u16 zero |
| 28–59 | Existing `Glyph.Native.Preprocess.v1` context SHA-256 |
| 60–91 | SHA-256 of `Glyph.Native.Program.v3` including its terminating NUL, then body bytes `[0,60)` and `[92,end)` |
| 92–97 | Three u16 tokens gating LS digital, RS digital and D-pad |
| 98–103 | Zero |

Sections follow contiguously in the order below. Total body length is `104 + 2P + 2K + 4B + 3G + 2O + 18N + 2F + 12E + 5T`. Admission checks that exact length before reading any section. Body and standalone wrapper ceilings are 3,336 and 3,341 bytes.

| Section | Bytes per entry | Layout and limits |
| --- | ---: | --- |
| Predicates P | 2 | Up to 96 descriptors. Bits 0–1 count all (0–2), 2–4 any (0–4), 5–8 none (0–9), others zero. Empty all/any/none lists qualify. |
| Tokens K | 2 | At most 768. Descriptor order then all, any, none order. `0` false, `0xffff` true, `id` original, `0x1000+id` remapped, `0x3000+id` one-based earlier predicate. Physical IDs 1–60 excluding 49. Output gates may reference any defined predicate. |
| Bundles B | 4 | Up to 187. Cardinal mask, u16 digital mask, modifier 0 (absent) or 1–M, M ≤16. Cardinal bit order is LS Left, Right, Down, Up, then RS Left, Right, Down, Up. Both sides of any axis in one record are invalid. Digital bits 0–11 are A, B, X, Y, button L, button R, trigger L digital, trigger R digital, Start, Select, Home, Capture. Bits 12 and 13 are L3 and R3 when supported by [command 10](../runtime_config/identity.md#expanded-command-10-extension). Bits 14 and 15 must be zero. |
| Groups G | 3 | Up to 59. Ascending unique original input, zero-based base bundle, local override count ≤8. |
| Overrides O | 2 | Up to 128. Group-contiguous pairs of zero-based predicate and bundle. Ordered by ascending unique source priority. Predicate ordinals must be unique within a group. |
| Nine-point assets N | 18 | Up to 128. Nine explicit X/Y byte pairs in numpad order 1–9, including neutral at 5. |
| Fixed assets F | 2 | Up to 128. One X/Y byte pair. |
| Effects E | 12 | 2–128. Target (0 LS, 1 RS), priority, u16 gate, u16 required modifiers, u16 forbidden modifiers, asset ordinal, selectors, required non-neutral axis mask, required neutral axis mask. Modifier bit 0 is role 1. Axis bits follow header order. Each pair of requirement masks is disjoint. |
| Trigger rules T | 5 | Up to 32. Target (0 L, 1 R), priority, u16 gate, raw analog byte. First eligible wins, default zero. |

Effect selector bits 0–1 choose X and bits 2–3 choose Y. Codes 0, 1 and 2 mean neutral, LS and RS within that dimension. Bit 4 chooses a fixed point and requires both source codes zero. Bit 5 skips an LS effect during active D-pad bypass. Bits 6–7 are reserved. Each target has exactly one unconditional priority-255 fallback with no eligibility restrictions. Effects and triggers are each strictly sorted by `(target, priority)`. Unsupported selectors, duplicate priorities in a target, out-of-range references and reserved bits are errors.

Policies 0–5 are Off, Neutral, Prefer Negative, Prefer Positive, Last and NR. Negative denotes Left or Down. Off preserves both cardinal flags in a conflict, with negative-first coordinate lookup. Modifier gates and ordinary-button outputs have no history tokens. The attached backend stream carries four axis-state bytes between samples.

## Compatibility of installed rows

An Ultimate Config row with SOCD pairs yields neutral. Each ABI3 package must supply a dedicated pair-free Ultimate row. A damaged native current revision refuses activation.

[Generic input cleaning](../../src/core/InputMode.cpp) handles other
inherited controller modes. The FGC and Split FGC **plates** in this beta
use Ultimate ABI3 profiles and the four native axis policies.

The offline compile report records the SHA-256 of the exact source file alongside program, preprocessing, body and wrapper digests. Source names and authored priority numbers belong to that source file. The inverse reconstructs a source that recompiles to the same body.

## Lifecycle and qualification

Boot, attach, active profile or Config row replacement, same-ID reload, generation change, Ultimate departure/return and backend reattachment cold-start the stream. Layer, modifier and effect changes preserve it. A powered WUP-028 polling gap preserves history within the attached session. Generation or attachment loss invalidates a speculative frame and retires its stream. Program bytes remain immutable throughout evaluation.

The Mk6 linker reserves 4,096 bytes of stack for core 0 and 2,048 for core 1. Review the modeled call chains against the smaller **2,048-byte core 0** and **1,152-byte core 1** budgets. The static RAM ceiling is 199,632 bytes. The program partition spans 1,568,768 bytes and the Fresh installer imposes a smaller input limit. See [measurements and reproduction steps](../../DEVELOPERS.md#ram-and-stack) and [Fresh image sizing](../../DEVELOPERS.md#flash-and-installation).

Check parser and codec agreement, storage recovery, linked resource usage and receiver traces. Record physical tests separately for each firmware revision and image. See [beta 1 hardware coverage](../CAPABILITIES.md).
