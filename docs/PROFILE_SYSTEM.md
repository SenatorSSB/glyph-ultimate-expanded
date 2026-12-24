# Ultimate profile system

Senscope compiles a profile for Glyph. The controller stores the compiled
program, settings and authoring metadata. Keep the original editable project
to preserve the source exactly.

## Representations

| Object | Contents | Used by |
| --- | --- | --- |
| [Native source](../profiles/README.md) | JSON with preprocessing, button groups, predicates, axis policies and effects | Offline compiler and fixtures |
| [Native body](architecture/ULTIMATE_NATIVE_ABI3.md#native-bytes) | GNP5 header, encoding 3, ABI 3 and packed sections | Input evaluator and `PackageBody.native_body` |
| [UltimateProfile](../schema/haybox/config.proto) | Schema version 5 in field 1, native body in field 8 | Stored profile wrapper and profile readback |
| [PackageBody](../schema/haybox/package.proto) | Version 2, name, rank, mode row, native body, optional RGB and authoring labels | One ITEM in a [complete replacement](WHOLE_SET.md#replace) |

The ITEM carries the **raw native body** in field 5. Passing the standalone
protobuf wrapper in that field adds a second header and fails validation.
A Config row selects the native engine with `ultimate_profile_engine = 1`.
This selector is independent of the program ABI and wrapper version.

## Boundary checks

- Recompile a [fixture](../tools/fixtures/ultimate_abi3/README.md) and compare
  the body and wrapper separately. Both have [byte limits](../DEVELOPERS.md#byte-limits).
- Match the program's preprocessing fingerprint to its Ultimate row.
  Use an empty Config SOCD pair list. The four axis policies live in the program.
- After a [whole-set upload](WHOLE_SET.md), verify the saved order, recompiled
  packages and startup defaults. A new store incarnation can reuse a numeric ID.
- For a gameplay discrepancy, trace the [frame contract](architecture/ULTIMATE_NATIVE_ABI3.md#frame-contract)
  with the held buttons for each sample. A single sample cannot reproduce a
  previous direction change under second input priority.
