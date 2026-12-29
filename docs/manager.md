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
| Costumes | Add, import, preview, rename, turn off, replace, export or remove costumes. Choose their heads, their order and their fighter |
| Alpha Editor | Give a costume Alpha-152's transparent look and change its colors |
| Model Editor | Change the colors, shine, textures, texture animations and taunt effects of a costume and see the result on the model right away |
| Stages | Import, rename, turn off or remove stages. Give them a picture. Export or edit the original stages |
| Music | Add your own songs and choose who uses them. See the [music guide](music.md) |
| GameBanana | Download and install mods |
| Options | Change the plugin settings and export models from the game |

**Remove** takes a mod out of `doa4lr.ini` and moves its files to the Windows Recycle Bin. Use **Turn off** if you only want to hide it.

## Several costumes at once

Click the box next to each costume, or press **T**. Then you can remove all of them or give them to another fighter.

A costume made for one fighter does not always fit another one. Check it in the game.

## Costumes from older games

Press **Import** in the Costumes tab. You can import costumes and story characters from:

- Dead or Alive 1 Ultimate (Xbox, on a disc of Dead or Alive Ultimate)
- Dead or Alive 2 Ultimate (Xbox)
- Dead or Alive 3 (Xbox)
- Dead or Alive 2 Hard*Core (PlayStation 2, Japan)

You need your own copy of the game. Choose the disc image (`.iso`), the game folder or single files. Then choose **Import all costumes**, or choose a fighter, select the costumes and press Import.

If you set **Old game folders** in Options, the manager remembers where each game is and does not ask again.

Story characters have no fighter of their own in DOA4, so the manager asks which fighter should get them. They are listed with their original file names. You can rename them later.

In the game, imported costumes have their own list for each game. To see all costumes in one list, turn off **Sort Costumes by Game** in the settings.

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
