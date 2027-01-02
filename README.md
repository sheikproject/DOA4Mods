# doa4mods

A mod plugin for **Dead or Alive 4** on Xbox 360. It adds new costumes, recolors and stages to the game **without replacing the original ones**, and adds new menus, a photo mode and online play.

It works on modded consoles (RGH / JTAG) and on Xenia. The game disc files and your save are not changed.

## What it adds

**Costumes**
- New costumes get their own slots on the character select screen.
- One costume can have several heads or hairstyles to choose from.
- Costumes that are on the disc but cannot normally be picked, such as Helena's opera dress.
- Alpha-152 can be selected.
- The costume list can be sorted by game.
- Any fighter can use Alpha-152's transparent look, in the colors you want.

**Stages**
- New stages can be added to the stage list, with their own name and picture.
- Hidden stages, such as the lower floors and the ones only seen in Story mode.
- All stages can be used in tag and team battles.
- Broken pieces of the stage can stay on the floor.

**In-game menus**
- **Mods:** turn mods on or off, preview them, remove them, or download new ones from GameBanana.
- **Music:** choose the fight song of each character. You can add your own songs too. See the [music guide](docs/music.md).
- **Gallery:** look at your own pictures from the folder `DOA4Mods\Gallery`, see pictures of other players online and send yours.
- **Extra settings** in Settings > Game > Others.

**Photo Mode**
- Pause a match and move the camera freely.
- Move the fighters and change their motion, expression and hands.
- Depth of field with your choice of blur and focus.
- Take pictures with START. They are saved in the Gallery.

**Online**
- Play DOA ONLINE against Xbox 360 consoles and PC players of [Dead or Alive 4 Online](https://github.com/Dwreckgg/doa4-online) (Rev 1 without DashLaunch only).
- Wear your added costumes. The other players see a normal one.
- See [the Online page](https://github.com/sheikproject/DOA4Mods/wiki/Online) of the wiki.

**Mod manager for PC**
- Add, preview, edit and remove mods in Windows, without editing files by hand. See [the mod manager guide](docs/manager.md).
- Change colors, shine and textures, and make effects.
- Import costumes and story characters from your own copy of DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core.
- Install doa4mods in [Dead or Alive 4 Online](https://github.com/Dwreckgg/doa4-online), the PC Recomp of the game.

The [wiki](https://github.com/sheikproject/DOA4Mods/wiki) explains everything step by step, with pictures.

## Which version of the game do I need?

| Game version | On console | On Xenia |
|---|---|---|
| Rev 1 (`default.xex` v0.0.0.9) | Everything | Yes, experimental |
| Original release (v0.0.0.6) | Costumes and stages. No Mods or Music menu, extra settings or depth of field | No |
| Original release + Title Update 1 (v0.0.1.6) | Costumes and stages. No Mods or Music menu, extra settings or depth of field | No |

If the plugin does not recognize your game version, it does nothing.

## Install

Download the zip for your setup from the **Releases** page. Each plugin zip has a different `doa4mods.xex`, so do not mix them.

| Your setup | Download |
|---|---|
| Console with DashLaunch | `doa4mods_dashlaunch.zip` |
| Console without a DashLaunch plugin (Rev 1 only) | `doa4mods_no_dashlaunch.zip` |
| Xenia on PC (Rev 1 only) | `doa4mods_xenia.zip` |
| Dead or Alive 4 Online, the PC Recomp | `DOA4ModManager.zip`. It installs doa4mods for you in Options > PC Recomp |
| Mod manager for Windows (optional) | `DOA4ModManager.zip` |

### Console with DashLaunch

1. Copy `doa4mods.xex` to your hard drive or USB drive.
2. Open `launch.ini` and add it to a free plugin line:
   ```ini
   [Plugins]
   plugin5 = Hdd:\doa4mods.xex
   ```
   Use `Usb:\doa4mods.xex` if you copied it to a USB drive.
3. Make a folder called `DOA4Mods` on the hard drive or USB drive (`Hdd:\DOA4Mods` or `Usb:\DOA4Mods`).
4. Restart the console and start the game. The plugin makes a new `doa4lr.ini` in that folder.
5. Now you can [add mods](#adding-mods).

### Console without a DashLaunch plugin

This way the game loads the plugin by itself. You need [Python](https://www.python.org/downloads/) on your PC, and an original Rev 1 `default.xex`.

1. Make a backup of your `default.xex`.
2. On your PC, put `patch_xex.py` and your `default.xex` in the same folder and run:
   ```
   python patch_xex.py default.xex default_patched.xex
   ```
   If it says it expected an unencrypted xex, run `xextool -e u -c b default.xex` first and try again.
3. Rename `default_patched.xex` to `default.xex` and copy it to the game folder on the console.
4. Make a folder called `DOA4Mods` in the game folder, next to `default.xex`.
5. Put `doa4mods.xex` in that folder.
6. If you used the DashLaunch version before, remove its line from `launch.ini`.
7. To play online, also copy `doa4online.xex` to that folder. It needs the original `anm.afs` of the game.
8. Start the game. The plugin makes a new `doa4lr.ini` in the `DOA4Mods` folder.
9. Now you can [add mods](#adding-mods).

### Xenia

You need **Xenia Canary** or **Xenia Edge**, and Rev 1 of the game with its **original** `default.xex`.

**First, find your Xenia folder.** This is the folder with the config file (`xenia-canary.config.toml` or `xenia-edge.config.toml`). It is not the same for everyone:

| Xenia | Usual folder |
|---|---|
| Canary | The folder with `xenia_canary.exe` |
| Edge | `Documents\Xenia` |
| Edge with a `portable.txt` file next to the .exe | The folder with `xenia_edge.exe` |

If you see a config file in more than one place, use the one with the newest date after you close Xenia. Older copies of Canary may also use `Documents\Xenia`.

**Then install the plugin:**

1. Close Xenia.
2. Extract the zip and copy its `plugins` folder into your Xenia folder. It must look like this:
   ```
   Your Xenia folder
   ├── xenia-canary.config.toml   (or xenia-edge.config.toml)
   └── plugins
       └── 544307D1
           ├── doa4mods.xex
           ├── plugins.toml
           └── DOA4Mods           (made on the first start, your mods go here)
   ```
3. Open the config file with Notepad and change these lines:
   ```toml
   allow_plugins = true
   writable_code_segments = true
   ```
   If there is a line called `enable_early_precompilation`, set it to `false`.
4. Turn off any other Xenia patches for Dead or Alive 4. They can conflict with the plugin.
5. Start the game.

`544307D1` is the ID of the game. Do not rename that folder. The first time the game starts, the plugin makes the `DOA4Mods` folder with a new `doa4lr.ini`. After that you can [add mods](#adding-mods).

## Adding mods

You do not need to create `doa4lr.ini` yourself. If it is missing, it is made for you:

- **The plugin** makes a new one the first time you start the game. It has no mods in it yet.
- **The mod manager** makes a new one when you choose your `DOA4Mods` folder. It also adds the costumes and stages it finds in that folder.

If you already have a `doa4lr.ini`, neither of them replaces it on start.

The easiest way is the [mod manager](docs/manager.md). On Rev 1 you can also download mods in the game, from the Mods menu.

To do it by hand: mods are listed in `DOA4Mods\doa4lr.ini`. To add a costume, copy its `.tpr` and `.cat` files to the `DOA4Mods` folder and add this to the file:

```ini
[my_ayane]
char  = 13
tpr   = aya06.tpr
cat   = aya06.cat
extra = ayaAA
```

- `[my_ayane]` is any name you like. Each costume needs a different one.
- `char` is the ID of the character. Ayane is 13. See the [list of character IDs](docs/characters.md).
- `extra` is the head or hair. Leave it out if the costume does not need one.

Restart the game and the costume will be on the character select screen.

Each plugin zip has a file called `doa4lr_example.ini`. To try it, copy it to `DOA4Mods` and rename it to `doa4lr.ini`.

[The full guide](docs/doa4lr.md) has the character numbers, stages, looks and all settings. The same example is [here](example/doa4lr.ini).

## Updates

On Rev 1, the main menu has a small window with your version, your type of installation and the list of changes. It also tells you when there is a new version.

Press **Y** to open the update window, then **A** to install the new version. The plugin knows if you use DashLaunch, no DashLaunch or Xenia, and downloads the right file. Restart the console afterwards, or only the game if you do not use DashLaunch.

The old version stays next to the new one as `doa4mods.xex.bak`.

The plugin connects to GitHub to look for updates and news, and to GameBanana for its mods. To turn off updates and news, open `doa4mods_update.txt` in your `DOA4Mods` folder and change `check 1` to `check 0`.

The mod manager looks for updates when it starts. You can turn that off in **Options > Updates**.

Versions before 1.9 cannot update themselves, so install 1.9 by hand.

## Making your own mods

To make or edit costumes and stages in Blender, use the [DOA4 Blender plugin](https://github.com/sheikproject/Various-Blender-Plugins/tree/main/DOA4/io_scene_doa4). It opens the game's model files and saves them back, ready for the `DOA4Mods` folder.

New to it? The [Blender plugin wiki](https://github.com/sheikproject/Various-Blender-Plugins/wiki/DOA4-Blender-Add%E2%80%90on-Home) explains how to install and use it.

## Controls

| Where | Buttons | What it does |
|---|---|---|
| Main menu | Y | What's new and updates (Rev 1 only) |
| Main menu | LB, RB | Change the mod in the new mods window (Rev 1 only) |
| Main menu | X | Open that mod in the Mods menu (Rev 1 only) |
| Character select in an online lobby | LB, RB | Choose one of your added costumes |
| During a match | START, then Photo Mode | Open Photo Mode |
| During a match | Click both sticks | Open or close Photo Mode |

The Mods, Music and Gallery menus are in the main menu (Rev 1 only).

## Problems

**The plugin does not load on Xenia**
- Check that `plugins` is in the same folder as the config file. This is the most common mistake.
- Check that `allow_plugins` is `true`. If Xenia changed it back, it was still open when you edited the file.
- Use the original `default.xex`, not a patched one.

**"Could not save" on Xenia**
- Do not keep Xenia inside `Program Files`.
- Right-click the `plugins` folder, open Properties and turn off "Read-only".

**A costume does not show up**
- Check that the file names in `doa4lr.ini` are the same as the files in the folder.
- Open `doa4mods_log.txt`. It says which costume was left out and why.

**Where is `doa4mods_log.txt`?**
- DashLaunch: the root of the hard drive or USB drive.
- Without DashLaunch: the game folder.
- Xenia: `plugins\544307D1`.

If you report a problem, please attach that file and say which game version and setup you use. For Xenia, attach `xenia.log` too.

## Uninstall

- **DashLaunch:** remove the line from `launch.ini` and restart the console.
- **Without DashLaunch:** put your original `default.xex` back.
- **Xenia:** delete the `plugins\544307D1` folder. Your mods are inside it, so move them first if you want to keep them.

## What is left to do

See [TODO.md](TODO.md) for what still needs testing, known problems and plans.

## Building

See [docs/building.md](docs/building.md).

## Notes

This is a fan project. It is not connected to Koei Tecmo, Team Ninja or Microsoft. The game is not included, and you need your own copy.

Made with help from Claude, I tested everything on a real Xbox 360 console, so let me know if it works correctly in Xenia.

The import of DOA2 Ultimate and DOA3 models uses code from [doa4-online](https://github.com/dwreckgg/doa4-online) by dwreckgg, with permission. Thank you!

The online mode is the Xbox 360 client of Dead or Alive 4 Online by Dwreckgg ([MIT license](src/online/LICENSE)), with a few changes. Dwreckgg also runs the server.

The small menu font is DejaVu Sans Bold ([license](https://dejavu-fonts.github.io/License.html)).
