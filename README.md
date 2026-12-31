# Glyph Ultimate Expanded

Free custom firmware for the **Glyph Mk6** box controller, built to be the most customizable tournament-legal box firmware for **Super Smash Bros. Ultimate**.

Set up your buttons in [Senscope](https://github.com/SenatorSSB/senscope-app), choose exact stick angles for your moves and switch between character layouts on Glyph’s screen.

[Features](#features) · [Try the editor offline](#try-it-in-senscope) · [Install the beta](#before-you-install) · [Manage profiles](#manage-profiles-with-senscope) · [Tournament legality](#tournament-legality)

## How it works

### Modifier structure

Hold a **modifier** to change where the stick goes. You can set the coordinates for each of the **nine numpad positions** independently. The eight outer keys represent directions. The center key, **5**, sets the output when you hold the modifier alone.

In this example, **Mod1 + →** gives you maximum walk speed and **Mod1 + ↘** aims a recovery steeply down. The arrows show what you press. The dots show where the stick goes. Coordinates are offsets from center, written as **[horizontal, vertical]**.

![Mod1 has eight separately adjustable directions and a ninth position for no direction. Right sends (59, 0), up sends (0, 40) and down-right sends (43, −63).](docs/images/mod1-grid.svg)

### Sublayers

A **sublayer** changes selected buttons while you hold another button. Here, holding the left thumb button gives you **Jump (X)**, **↑** and **B** side by side for B-Hop. **Tilt1** stays in place.

| Base layout · Z, B, X, Tilt1 | B-Hop · X, ↑, B, Tilt1 |
| :---: | :---: |
| ![The lower right row is Z, B, X and Tilt1.](docs/images/sublayer-base.png) | ![Holding the highlighted left thumb button changes the lower right row to X, left stick up, B and Tilt1.](docs/images/sublayer-held.png) |

## Features

### Keep your movement angles when you customize attacks

With the same Mod1 button, you can give ↘ a different angle for **A** and **B**. Release the attack or special button and your original angle returns.

![Mod1 and right give max walk at (59, 0). Mod1 and down-right aim 60 degrees down at (43, −63). With A the angle changes to 20 degrees down at (59, −31). With B it changes to 70 degrees down at (35, −70).](docs/images/angles.svg)

- **Movement.** Hold Mod1 + → for maximum walk from a standstill.
- **Recovery.** Once you’ve started Up B, use Mod1 + ↘ to aim a move such as Pikachu’s Quick Attack about 60° down.
- **Attacks.** From a standstill, press Mod1 + ↘ with A for a down-angled forward tilt on fighters that support it. Use B instead for Down B with a rightward input.

These examples use the GameCube adapter.

### Example: Choose between Side B and Neutral B while holding forward

With **Pikachu**, hold → and press B for Skull Bash. To jump forward and use Thunder Jolt without letting go of →, set B to center the stick only while Jump is held. Jump still works normally.

![Pikachu example. Right and B give Skull Bash. Keep Jump held when pressing B for Thunder Jolt.](docs/images/special.svg)

### More ways to customize your layout

- **RARs and iRARs.** Keep holding → and use a modifier to send a smaller input to the left. Release it to go right again.
- **Tilt Stick.** Let your left stick choose which way your up and down tilts face. For example, hold ↙ and press C-Up for an up tilt to the left.
- **Character profiles.** Save up to 30 layouts with their own button colours. Choose different startup profiles for Switch USB and the GameCube adapter.

**Advanced setups.** Glyph supports complex profiles that combine modifiers, nested sublayers and exceptions for specific button combinations. To build one, explore [how rules and priorities work in Senscope](https://github.com/SenatorSSB/senscope-app/blob/main/docs/handbook/07-stick-rules.md) or [work with an AI agent](https://github.com/SenatorSSB/senscope-app#with-an-external-assistant) to design and test it.

## Use

### Try it in Senscope

[Download Senscope](https://github.com/SenatorSSB/senscope-app/releases) on your computer. Leave Glyph unplugged and choose **Create a profile offline**. Open **Controller → Inputs → Try holds** to see how your buttons work together.

The examples above are custom layouts. You can rename, change or replace any starter modifier in [Senscope](https://github.com/SenatorSSB/senscope-app).

### Before you install

**Glyph Mk6 only.** Download [Senscope Beta 1, patch 1](https://github.com/SenatorSSB/senscope-app/releases) and the [firmware](https://github.com/SenatorSSB/glyph-ultimate-expanded/releases) separately.

| What’s on your Glyph? | Choose one file |
| --- | --- |
| Glyph Ultimate Expanded, starting with the public Beta 1 | **Update** (`-update.uf2`) keeps your profiles, order, startup choices and settings. |
| Official Limit Labs firmware, another project or an older development build | **Fresh Install** (`-fresh.uf2`) **erases all profiles and settings** and installs four starters. |

1. [Back up first](docs/USAGE.md#which-file-fits). If you already play on Expanded, open the new Senscope first and choose **Download from Glyph → Export saved set**.
2. With Glyph unplugged, hold **MB1** (the leftmost small menu button) and connect USB. Release MB1 when the **RPI-RP2** drive appears.
3. Copy just the file you chose to that drive. Keep Glyph connected while it restarts. After an Update, download from Glyph again to check your list.

[If the drive doesn’t appear](docs/USAGE.md#if-the-update-drive-is-missing)

This unofficial firmware builds on [Limit Labs FW-Glyph](https://github.com/LimitLabs/FW-Glyph) and [HayBox](https://github.com/JonnyHaystack/HayBox). Use the matching Senscope beta to edit your profiles. The official Configurator, stock firmware and older development builds are unsupported.

### Match your physical plate

Fresh Install puts **all four starter profiles** on Glyph. Match the buttons on your controller to the layouts below. The small menu buttons are left out.

![Everything uses Starter Full, Platform Fighter uses Starter Plat, FGC uses Starter FGC and Split FGC uses Starter Split.](docs/images/plates.svg)

After Fresh Install, Glyph starts on **Starter Full**. If you have a different plate, open the system menu, choose **Profile** and select the matching starter for your current connection. You can customize it in Senscope.

### Manage profiles with Senscope

1. Connect Glyph to your computer. After startup, press **MB1** and choose **Connect to Configurator**. On Everything and Platform Fighter, you can skip the menu by holding **RT2** while plugging in USB. In Senscope, choose **Glyph → Download from Glyph**. Under **Profile sets · backups and agent tools**, choose **Export saved set** for a backup.
2. Rename, remove or reorder profiles. To include a local design, choose **Prepare for Glyph** in that profile. Check the **Working copy** and **Startup defaults** for each connection.
3. Choose **Upload to Glyph** once. **Even one edit replaces the entire list.** Keep USB connected until **Saved to Glyph** confirms verification, then disconnect and restart.

**More profiles can mean longer waits.** Starting Glyph, switching profiles, connecting to Configurator and transferring profiles can all take longer with a large library. For a faster start, back up the full list on your computer and keep only your everyday profiles on Glyph.

[Illustrated editor handbook](https://github.com/SenatorSSB/senscope-app/tree/main/docs/handbook) · [Glossary](GLOSSARY.md) · [Report a firmware bug](https://github.com/SenatorSSB/glyph-ultimate-expanded/issues)

## Tournament legality

### Ultimate legality

**Glyph Ultimate Expanded is legal for Ultimate.** The firmware was designed specifically for Ultimate rulesets. There’s no turbo, no macros and no scripted inputs, so you can’t program a sequence for later frames.

#### What does stateless mean?

The buttons you hold together determine the output. You can assign each combination independently of what those buttons do alone or in other combinations.

![Example result. One button sends B. Holding it together with its neighbor sends A and Z instead.](docs/images/stateless.svg)

**[SOCD cleaning](GLOSSARY.md) is the only feature that can break statelessness.** It’s generally accepted across Ultimate tournaments and decides what happens when you hold **← and →** or **↑ and ↓** together. Only the two **second input priority (2IP)** options remember which direction you pressed first. Neutral and fixed priority use the current inputs alone.

Hold ←, add →, then release → while still holding ←.

- **2IP with reactivation** returns to ←. All four starter profiles use this option.
- **2IP without reactivation** returns to neutral. Release and press ← again to move left.

### Melee legality

lol.

## For developers and support

### For developers

Read the [developer guide](DEVELOPERS.md) before changing the profile format, memory layout or storage code. It shows where the tightest byte limits come from, how to measure them and what to retest. Both the Senscope browser and its direct CLI use the [complete-set protocol](docs/WHOLE_SET.md).

<details>
<summary>Compile an example profile offline</summary>

Run with Python 3.11 or newer from the repository root.

```sh
python3 tools/glyph_bundle_native.py compile tools/fixtures/ultimate_abi3/sparse.json
```

This checks a synthetic ABI3 example and prints its size and hashes. Change a
copy of the example to experiment. Keep your original JSON, preprocessing
settings and compile report. The output cannot install a controller profile.

</details>

- [Using the firmware, update limits and recovery](docs/USAGE.md)
- [How contribution bundles work](docs/architecture/ULTIMATE_NATIVE_ABI3.md)
- [Authoring and checking an ABI3 profile](profiles/README.md)
- [Build from source, test and contribute](CONTRIBUTING.md)
- [Changes](CHANGELOG.md) · [Report a vulnerability](SECURITY.md)

See the [GPLv3 license](LICENSE), [modifications](NOTICES.md) and
[third-party terms](THIRD_PARTY_NOTICES.md).

### Support the developer

Senscope and Glyph Ultimate Expanded are free for everyone. If you’d like to support their development, you’re welcome to chip in.

As a thank-you, you’ll also receive the **Ultimate Box Guide PDF** when it’s ready.

<a href="https://ko-fi.com/s/b9df3185d7"><img src="https://cdn.prod.website-files.com/5c14e387dab576fe667689cf/670f5a01cf2da94a032117b9_support_me_on_kofi_red.avif" width="240" alt="Support the developer on Ko-fi"></a>
