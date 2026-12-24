# DOA4 Mod Manager

A Windows program to manage your `DOA4Mods` folder, so you do not have to edit `doa4lr.ini` by hand. Its menus use graphics from your own copy of the game.

## Start

1. Download `DOA4ModManager.zip` from the **Releases** page and extract it.
2. Run `DOA4ModManager.exe`. You do not need to install anything else.
3. Choose your game folder. It is the one with `default.xex` and the `.afs` files.
4. Choose your `DOA4Mods` folder. If it has no `doa4lr.ini`, the manager makes a new one and adds the costumes and stages it finds in the folder.

You need Windows 10 or 11 (64-bit).

If your mods are on the console, copy the `DOA4Mods` folder to your PC, make your changes and copy it back.

## What it does

| Tab | What you can do |
|---|---|
| Costumes | Add, preview, rename, turn off, replace, export or remove costumes. Choose their heads |
| Alpha Editor | Give a costume Alpha-152's transparent look and change its colors |
| Specular Editor | Change the shine of each part of a costume |
| Textures | Paint or replace textures and see the result on the model right away |
| Stages | Add, turn off or remove stages |
| Music | Add your own songs and choose who uses them. See the [music guide](music.md) |
| GameBanana | Download and install mods |
| Options | Change the plugin settings and export models from the game |

**Remove** takes a mod out of `doa4lr.ini` and moves its files to the Windows Recycle Bin. Use **Turn off** if you only want to hide it.

## Updates

The manager looks for a new version when it starts. If there is one, a window shows what changed. Press **Update now** and it downloads the new version, installs it and restarts.

You can open this window from **Options > Updates**. There you can also turn off the check at start.

This only updates the manager. The plugin on your console updates itself from the game's main menu.

## Problems

**Windows says it does not know the program**
- Click "More info", then "Run anyway".

**Cloth or hair looks wrong in the preview**
- The preview needs an unencrypted `default.xex` for this. Make a copy named `default_.xex` in the game folder with xextool:
  ```
  xextool -e u -c b -o default_.xex default.xex
  ```

**The preview looks different from the game**
- The preview is close to the game, but not exactly the same. Check the costume in the game too.

## Running it from the source code

You need Python 3 on Windows with Pillow and NumPy:

```
pip install pillow numpy
python manager/doa4_mod_manager.py
```

The model preview uses a separate program, `doa4pc.exe`. Its source code is not in this repo. To get the preview, copy `doa4pc.exe` to `manager/modmanager`. You can find it in `%LOCALAPPDATA%\DOA4ModManager` after you run the released version once.
