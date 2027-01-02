# Building

## Plugin

You need Windows, the Xbox 360 XDK and xextool. They are not included.

Open a Command Prompt in this folder and run:

```
set DOA4_XDK=C:\path\to\XDK
set DOA4_XEXTOOL=C:\path\to\xextool.exe
build.cmd
```

This makes four versions:

| File | For |
|---|---|
| `build\doa4mods.xex` | DashLaunch |
| `build\title\doa4mods.xex` | Console without a DashLaunch plugin |
| `build\xenia\plugins\544307D1` | Xenia |
| `build\recomp` | Dead or Alive 4 Online, the PC Recomp |

The last one also needs Python 3 and Visual Studio 2022 with C++. Set `DOA4_VCVARS` to your `vcvars64.bat` if it is not in the usual folder. `src/recomp/bridge.c` explains how it works. To put it in the mod manager, copy the two files of `build\recomp` to `manager\modmanager\recomp` before you build the manager.

The online mode is in `src/online`. Run its own `build.cmd` to make `build\doa4online.xex`. It is the Xbox 360 client of [Dead or Alive 4 Online](https://github.com/Dwreckgg/doa4-online) by Dwreckgg. Changed parts are marked with `doa4mods:`.

### Blank pictures

The released versions have a few small pictures from the game: the character icons, the menu font and the room in the Mods menu. They are not in this source code. These files are blank instead:

- `src/lifebar_icons.h`
- `src/game_font.h`
- `src/nik_room.h`

A version you build yourself works, but those pictures and some menu text will be missing.

### Size limit

The DashLaunch version must not be larger than `0xE0000` bytes in memory, and it is very close to that size. If it gets larger, it can overlap other plugins.

### Updates

The plugin gets its updates from the `update` folder of the GitHub repo. `update.txt` in that folder is signed, and the plugin refuses anything that was not signed with the right key.

If you publish your own version, make your own key and put its public half in the plugin before you build:

```
openssl genrsa -out private.pem 2048
python tools/sign_update.py --header private.pem src/update_key.h
```

Also change the address (`UPD_SITE`) in `src/upd_core.h`, and `REPO` in `manager/modmanager/updater.py`. After building, make the `update` folder:

```
python tools/sign_update.py . private.pem build
```

Never upload `private.pem`. Anyone who has it can make updates that the plugin accepts.

### Publishing a new version

1. Change `PLUGIN_VERSION` in `src/doa4mods.c` and `VERSION` in `manager/modmanager/updater.py`, and add the changes to `CHANGELOG.md`.
2. Build, then make the `update` folder.
3. Publish a release. Its tag must be the version, such as `v1.25`, and the manager's file must be called `DOA4ModManager.zip`.
4. Upload `CHANGELOG.md` and the whole `update` folder to the repo. From then on, the plugin offers the new version.

## Mod manager

You need Windows, Visual Studio with C++, and Python 3 with Pillow and NumPy. Copy `doa4pc.exe` to `manager/modmanager` first (see [the mod manager guide](manager.md)), then run:

```
python manager/build_exe.py
```

The result is `build\manager\DOA4ModManager.zip`.

Two things from the released zip are not in this source code: `xma2encode.exe`, and the picture of the program. To give your own version a picture, save it as `manager/exe/icon.ico`.
