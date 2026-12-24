# Glyph Ultimate Expanded glossary

[Back to Glyph](README.md) · [Find the buttons](docs/USAGE.md#find-the-buttons) · [Installation](docs/USAGE.md#which-file-fits) · [For developers](DEVELOPERS.md)

## Installing and connecting

| Term | What it means |
| --- | --- |
| Firmware | The program installed on the controller. The Senscope editor runs on your computer. |
| UF2 and Fresh Install | A UF2 is a firmware file copied to the controller’s boot drive. The Fresh file in this beta clears all saved profiles and settings and installs four starters. |
| MB1 | The leftmost small menu button. Hold it while plugging in USB for the RPI-RP2 firmware drive. Press it after startup for the system menu. |
| BOOTSEL | Recessed recovery button. Use only if MB1 cannot open the update drive. It bypasses the installed firmware. |
| System menu | Press MB1 after startup. Choose **Profile** to select a layout or **Connect to Configurator** to edit your profiles in Senscope. |
| Configurator | The mode for reading and writing profiles over USB. Choose **Connect to Configurator** after startup. On Everything and Platform Fighter you can also hold **RT2**, the bottom button of the right thumb cluster, while plugging in. |
| Connection or route | The way Glyph reports inputs during play. Profiles can support DInput, XInput, GameCube or Switch USB. Switch USB is a direct connection. GameCube play on Switch uses an adapter. |
| Startup default | Which compatible profile to load for a particular connection. A choice for GameCube can differ from the choice for Switch USB. |

[Check the tested connections](docs/CAPABILITIES.md) · [Match your plate](README.md#match-your-physical-plate)

## Buttons and sticks

| Term | What it means in play |
| --- | --- |
| Box or rectangle controller | A controller with buttons for stick directions. Holding ↑ and → together can send a diagonal. |
| Plate | The physical arrangement of buttons on Glyph. Match it to Everything, Platform Fighter, FGC or Split FGC. |
| Factory starter | One of four editable profiles installed by Fresh Install. Senscope’s **New profile** starts with a separate template. |
| Assignment | What a physical button sends. Two buttons can both send A. Releasing one still leaves A held if the other stays down. |
| Left stick and right stick | Two independent sets of directions. Players also call the right stick the C-stick. Check your in-game bindings. |
| Offset | A stick position measured from center, written as [horizontal, vertical]. Positive values point right and up. On a factory starter, → with Tilt1 gives [59, 0], Tilt2 gives [35, 0] and Flipper gives [−59, 0]. |
| Modifier | A held control that changes stick positions. Each of the nine positions, including the one with no direction pressed, can have its own value. |
| Base and sublayer | Base is your usual layout. A sublayer changes selected assignments during a hold. For example, your A button could send X until you release the hold. |
| Priority | Which assignment or rule wins if several apply at once. You can choose a different order for each button and for each stick’s output. |
| SOCD cleaning | Simultaneous opposite cardinal directions. The rule decides what happens when you hold ← and → together or ↑ and ↓ together. You can set each axis on each stick separately. |
| 2IP | Second input priority. Hold ← and add →. The newer direction wins. Release → and the factory starters return to ← **with reactivation**. Choose **without reactivation** to stay neutral until you release and press ← again. If both directions arrive together, the axis starts neutral. |

## Profiles and recovery

| Term | What to keep in mind |
| --- | --- |
| Profile | One layout with button assignments, stick rules, lighting and supported connections. The four factory starters are editable and count toward the limit of 30. |
| ABI3 | The format of the program inside each Ultimate profile. Senscope compiles it from your project. Keep the original editable file as well. |
| Working copy | The complete list you are preparing in Senscope. Edits, moves and removals stay on your computer until you choose **Upload to Glyph**. |
| Retained copy | The list Senscope keeps when an upload starts. Use it to check or retry an interrupted upload. Your **Export saved set** backup contains the previous list if you exported it before editing. |
| Profile set | The ordered profiles and startup choices. **Export saved set** saves a backup. **Upload to Glyph** replaces the entire set, including removals. |
| Readback | Senscope reads back the saved list to verify the upload. Wait for **Saved to Glyph** before disconnecting. |
| Recovery required | Gameplay can be unavailable after an interrupted write. Keep the retained copy and reconnect through Configurator to check the result before attempting a retry. |
| RGB | The red, green and blue components of button lighting. Per-profile colours and the overall brightness setting are separate. |

[Manage profiles with Senscope](README.md#manage-profiles-with-senscope) · [Recover after an interruption](docs/USAGE.md#recovery) · [Profile format](docs/PROFILE_SYSTEM.md)
