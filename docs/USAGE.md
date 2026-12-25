# Using Glyph Mk6

| What do you want to do? | Start here |
| --- | --- |
| Install Glyph Ultimate Expanded for the first time | [Fresh Install](#which-file-fits) |
| Play with a different layout | [Choose a profile on Glyph](#choose-a-profile-on-glyph) |
| Edit buttons, change the order or set a startup profile | [Download and upload in Senscope](#download-and-upload) |
| Keep a brightness setting after reconnecting | [Save brightness](#save-brightness) |
| Get back to playing after an interrupted upload | [Recovery](#recovery) |

**Already running the beta?** You can change profiles without installing firmware again. Fresh Install erases your profiles and settings.

## Find the buttons

![Everything plate. The first four small menu buttons from the left are MB1 to MB4. RT2 is at the bottom of the right thumb cluster.](setup-buttons.svg)

- **MB1** opens the menu after startup. Inside the menu, use **MB2** and **MB3** to scroll, **MB4** to select and **MB1** to go back.
- **MB1 held while connecting USB** opens the firmware drive. Use this for installation.
- **RT2 held while connecting USB** goes straight to Configurator for Senscope. This shortcut is available on Everything and Platform Fighter. All four plates can use the menu.

If Glyph shows **No Console Detected**, turn on the console or connect the adapter, then choose **Retry**. To return to play after using Configurator, reconnect Glyph without holding RT2.

## Which file fits?

Use the **Mk6 Fresh UF2** from [Glyph Releases](https://github.com/SenatorSSB/glyph-ultimate-expanded/releases). For beta 1 the filename ends in `-fresh.uf2`. Download [Senscope](https://github.com/SenatorSSB/senscope-app/releases) separately for your computer.

> **Fresh Install erases all profiles, startup choices and settings.** Back up with your current firmware’s tools first. Keep the original firmware if you might switch back. Senscope cannot import profiles from stock firmware or earlier development versions.

1. Check that you have the backup and the Mk6 UF2. Compare the file’s SHA-256 with the value on the release page using the steps below.
2. With Glyph unplugged, hold **MB1** and connect it to your computer with a USB data cable. Release MB1 when the **RPI-RP2** drive appears. [No drive?](#if-the-update-drive-is-missing)
3. Copy the UF2 once to **RPI-RP2**. Release all buttons and leave the cable connected while Glyph restarts. Look for **Starter Full** on the screen. No separate wipe is needed.

<details>
<summary>Check the downloaded file on Windows, Mac or Linux</summary>

Open a terminal in the download folder. These examples use the beta 1 filename.

| System | Command |
| --- | --- |
| Windows PowerShell | `Get-FileHash .\glyph-expanded-v0.1.0-beta.1-fresh.uf2 -Algorithm SHA256` |
| Mac | `shasum -a 256 glyph-expanded-v0.1.0-beta.1-fresh.uf2` |
| Linux | `sha256sum glyph-expanded-v0.1.0-beta.1-fresh.uf2` |

Compare the 64 letters and digits, ignoring capitalization. If they differ, download the UF2 again from the same release and check the new copy before installing.

</details>

## Choose a profile on Glyph

Fresh Install gives you four editable profiles. All connections start with **Starter Full**. [Compare your plate with the pictures](../README.md#match-your-physical-plate).

| Your plate | Choose on Glyph |
| --- | --- |
| Everything | Starter Full |
| Platform Fighter | Starter Plat |
| FGC | Starter FGC |
| Split FGC | Starter Split |

1. Connect the way you’ll play. Once Glyph starts, press **MB1**.
2. Scroll to **Profile** with **MB2** or **MB3** and press **MB4**.
3. Choose the profile with **MB4**. Check the name on the screen after Glyph restarts.

Each connection remembers its own choice. For example, changing the profile while playing through a GameCube adapter leaves the Switch USB choice alone. To set several at once, use **Startup defaults** in Senscope.

The menu shows only profiles that work with the current connection. If Glyph starts with no usable selection, choose another profile from the menu. If the list is empty, [add a compatible profile in Senscope](#download-and-upload). For **Recovery required**, follow [Recovery](#recovery).

## Download and upload

Use the matching Senscope beta. Open the launcher and keep its small window open while you work in Chrome. If you prefer the terminal, follow the [direct CLI guide](https://github.com/SenatorSSB/senscope-app/blob/main/tools/profile/README.md#connect-directly-to-glyph). Only one app or tab can use the USB connection at a time.

1. **Connect.** Plug Glyph into the computer. After startup, press **MB1** and choose **Connect to Configurator**. On Everything or Platform Fighter you can also hold **RT2** while plugging in.
2. **Read and back up.** In Senscope choose **Glyph → Download from Glyph** and select the controller. Under **Profile sets · backups and agent tools**, choose **Export saved set**. This file includes your profiles, their order and the startup choices.
3. **Make changes.** Use the table below. Your **Working copy** is the list you’re preparing. **Last read from Glyph** shows what was on the controller when you connected.
4. **Review and upload.** Keep 1–30 profiles and check **Startup defaults** for each connection. Choose **Upload to Glyph** once. **Even a single edit replaces the entire list.** A profile missing from the working copy will be removed.
5. Keep the cable connected and the page open until **Saved to Glyph** confirms the result. Disconnect and restart Glyph before playing.

| Change | What to do before uploading |
| --- | --- |
| Edit a profile on Glyph | Choose **Edit** beside its name. Make your changes, choose **Prepare for Glyph**, then replace the original or **Add as a copy**. |
| Add a profile from My Profiles | Open it, choose **Prepare for Glyph**, then **Add to list**. If you edit it again, choose **Update queued copy**. |
| Change names or order | Choose **Rename** and **Stage rename**. Use the arrows to reorder. With five or more profiles, you can also choose **Move to position**. |
| Remove a profile | Choose **Delete**. Check the removed entries and update any startup choices that used them. **Undo last change** reverses the last edit before upload. |

[Illustrated steps in the Senscope handbook](https://github.com/SenatorSSB/senscope-app/blob/main/docs/handbook/10-apply.md)

## Waiting for Glyph

A long list can slow down startup, profile switching, entering Configurator and transferring profiles. For quicker everyday use, back up the full set and keep just your regular profiles on Glyph.

## Save brightness

Open **RGB Brightness** and adjust the level with **MB2** and **MB3**. Press **MB4** between games to save it. Play can pause while **Saving brightness…** is on screen. When you see **Saved**, press **MB1** to return.

For a temporary change, go back with **MB1** without saving. The overall level is separate from the button colours in each profile.

## If the update drive is missing

Try a USB data cable connected directly to the computer and reconnect with **MB1 already held**. If you see Configurator instead, unplug and check that you’re holding the leftmost menu button.

If MB1 still doesn’t open **RPI-RP2**, use the recessed **BOOTSEL** button. It bypasses the installed firmware. Unplug Glyph, hold **BOOTSEL** while connecting USB, then release it when the drive appears. Continue with step 3 of [Fresh Install](#which-file-fits). If the drive still doesn’t appear, try another data cable and USB port.

## Recovery

A missing confirmation can mean the upload finished. Check what Glyph saved before sending anything again. If Glyph shows **Recovery required**, gameplay may be unavailable until you restore the set.

**Used the CLI?** Keep the retained file and follow the [CLI recovery steps](https://github.com/SenatorSSB/senscope-app/blob/main/tools/profile/README.md#after-an-interruption).

### Check an upload from Senscope

1. Reopen Senscope the same way, with the same Chrome profile. Choose **Download retained copy** if available to keep the intended set as a file.
2. If the app closed while Glyph stayed powered, wait for the write to finish, then unplug and reconnect USB. Return to Configurator and choose **Download from Glyph**.
3. If Senscope confirms the saved set matches your upload, disconnect and restart Glyph. No second upload is needed.
4. Otherwise, choose **Review retained set**. Check the profiles and startup defaults, then choose **Upload again**. If the browser copy is gone and Glyph needs recovery, use **Replace entire set from file** with the exact interrupted set.

### If the complete upload cannot restart

Save a copy of the intended set outside the browser first. **Fresh Install erases everything on Glyph.** If you accept that loss, follow [Fresh Install](#which-file-fits) and download the four starters in Senscope. Choose **Replace entire set from file**, select your saved set, review it and choose **Upload to Glyph** once. **Open profile set** merges profiles and could leave unwanted starters in the list.

## Configuration limits for developers

See [byte limits and storage layout](../DEVELOPERS.md#byte-limits), the [profile format](PROFILE_SYSTEM.md) and the [complete-set protocol](WHOLE_SET.md).
