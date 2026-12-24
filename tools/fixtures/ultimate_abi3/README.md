# ABI3 host fixtures and capacity evidence

Each of the five synthetic profiles has a JSON source, native body, schema-5 standalone wrapper and chronological trace with the same filename stem. The oracle computes each sample from original held inputs and the preceding four axis histories. `cardinals` describes cleaned directions in LS Left/Right/Down/Up, RS Left/Right/Down/Up order. `digitalCardinals` applies the explicit digital gates. D-pad bits are Left, Right, Down, Up. LS and RS coordinates and the two analog trigger outputs are raw bytes.

| Stem | Principal observation | Body bytes |
| --- | --- | ---: |
| multi | RF1 emits LS Right+Up, RS Left+Down, A+B+R and Dual. Holding the four opponents leaves digital mask 35 and the modifier's non-center neutral LS point (131,127). | 223 |
| last | LT3 selects Right on held RF1 and replaces A. RF2 under LT3 is a second Right contributor. LF3 supplies Left. | 179 |
| nr | The same sources exercise a logical release, handoff and re-entry under no-reactivation. | 179 |
| sparse | RF1 activates the LS-only effect, RF3 the RS-only mixed lookup, RF4 the dual-stick role and RF2 a no-effect role. With LF1, LF5, RT5 and RF3 held the result is LS (228,28), RS (161,165). | 326 |
| fixed | RF4 activates the fixed point (213,71) and B over an independent Last-policy history. | 200 |

## Reproduce the sparse fixture

Run from the repository root in a POSIX shell. This example uses Python 3
and `cmp`. It writes only to a new temporary directory. The decoder takes the
preprocessing object separately because only its digest is stored in the body.

```sh
fixtures=tools/fixtures/ultimate_abi3
compiler=tools/glyph_bundle_native.py
work=$(mktemp -d)
python3 "$compiler" compile "$fixtures/sparse.json" --body "$work/sparse.gnp5" --wrapper "$work/sparse.pb"
cmp "$fixtures/sparse.gnp5" "$work/sparse.gnp5"
cmp "$fixtures/sparse.pb" "$work/sparse.pb"
python3 -c 'import json, sys; json.dump(json.load(sys.stdin)["preprocessing"], sys.stdout)' < "$fixtures/sparse.json" > "$work/context.json"
python3 "$compiler" decode "$work/sparse.gnp5" "$work/context.json" > "$work/decoded.json"
python3 "$compiler" compile "$work/decoded.json" --body "$work/recompiled.gnp5"
cmp "$work/sparse.gnp5" "$work/recompiled.gnp5"
python3 tools/test_glyph_bundle_native.py
```

All three comparisons should succeed. Expect 326 body bytes and 331 wrapper
bytes. The decoder assigns ordinal names and recovers relative override order.
The original labels and numeric priorities remain in the authored source.
The two compile reports can therefore differ in `sourceSha256` while
`bodySha256` and `wrapperSha256` match.

To inspect the full generated corpus, run
`python3 tools/fixtures/ultimate_abi3/fixtures.py --out "$work/generated"`
in the same shell. The unit test already compares regenerated files against
the tracked fixtures.

[Source schema](../../../profiles/schema/glyph-native-ultimate-profile.v3.schema.json) · [Compiler and validator](../../glyph_bundle_native.py) · [Chronological oracle](oracle.py) · [Exact sizes and hashes](sizes.json)

## Extent and admission vectors

The 130-byte minimal body contains one fixed (128,128) asset and independent LS/RS fallback effects. The 3,336-byte stress body has 96 predicates, 58 groups, 128 overrides, 128 stick effects and 32 trigger rules. Separate bodies exercise each individual structural count at its representable maximum. Section maxima cannot all coexist under the aggregate body cap.

The matrix tests both signed axis orders across four independent axes and six policies, all 256 four-sample paths for each policy, layer and alias handoffs, the 18 legal target/X-source/Y-source combinations, all 256 raw cardinal masks, modifier combinations, gate projections and trigger priorities. A separate malformed corpus includes every prefix truncation of a signed nontrivial fixture, trailing bytes, bad identity, and deliberately recomputed program digests on semantic mutations. This exercises the admission rules beyond checksum rejection.

[Matrix and malformed corpus](matrix.py)
