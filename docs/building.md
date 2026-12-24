# Building

## Plugin

You need Windows, the Xbox 360 XDK and xextool. They are not included.

Open a Command Prompt in this folder and run:

```
set DOA4_XDK=C:\path\to\XDK
set DOA4_XEXTOOL=C:\path\to\xextool.exe
build.cmd
```

This makes three versions:

| File | For |
|---|---|
| `build\doa4mods.xex` | DashLaunch |
| `build\title\doa4mods.xex` | Console without a DashLaunch plugin |
| `build\xenia\plugins\544307D1` | Xenia |

### Blank pictures

The released versions have a few small pictures from the game: the character icons, the menu font and the room in the Mods menu. They are not in this source code. These files are blank instead:

- `src/lifebar_icons.h`
- `src/game_font.h`
- `src/nik_room.h`

A version you build yourself works, but those pictures and some menu text will be missing.

### Size limit

The DashLaunch version must not be larger than `0xE0000` bytes in memory, and it is already at that size. If it gets larger, it can overlap other plugins.

## Mod manager

You need Windows, Visual Studio with C++, and Python 3 with Pillow and NumPy. Copy `doa4pc.exe` to `manager/modmanager` first (see [the mod manager guide](manager.md)), then run:

```
python manager/build_exe.py
```

The result is `build\manager\DOA4ModManager.zip`.

Two things from the released zip are not in this source code: `xma2encode.exe`, and the picture of the program. To give your own version a picture, save it as `manager/exe/icon.ico`.
