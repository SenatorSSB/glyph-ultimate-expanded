# Create or edit an Ultimate profile

| Starting point | What to do in Senscope |
| --- | --- |
| A profile on your Glyph | [Download the saved set](../docs/USAGE.md#download-and-upload) and choose **Edit** beside its name. |
| A new layout | Open **My Profiles → Create a profile offline** or **New profile**. Pick your plate and choose whether to start with button assignments. |
| One of the four original Glyph starters | [Choose the starter for your plate](https://github.com/SenatorSSB/senscope-app/tree/main/profiles/starters). Import the `.senscope.json` project in **My Profiles**. |

**New profile** has different starting assignments from the profiles installed by Fresh Install. To keep your current layout, begin with **Edit**.

Use **Controller → Inputs → Try holds** to test a press, a combination and what happens as you release each button. **Save locally** keeps the project in this browser. When you want it on the controller, choose **Prepare for Glyph**, then [review the complete list and upload](../docs/USAGE.md#download-and-upload).

## For developers

Use a copy of the [sparse example](../tools/fixtures/ultimate_abi3/sparse.json) to work on the compiler. See the [ABI3 schema](schema/glyph-native-ultimate-profile.v3.schema.json) and [fixture guide](../tools/fixtures/ultimate_abi3/README.md). Run from the repository root.

```sh
python3 tools/glyph_bundle_native.py compile tools/fixtures/ultimate_abi3/sparse.json
```

The report covers one native program. Keep the source and matching preprocessing context. Senscope imports the complete project and uploads an ordered set. The compiler fixture and generated report are not portable projects.
