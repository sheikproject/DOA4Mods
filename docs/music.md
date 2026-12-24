# Custom music

You can add your own songs to the game and choose which fighter uses them. The music tool is in the **Music** tab of the [mod manager](manager.md).

## What you need

| File | Do I need it? | Where to get it |
|---|---|---|
| `bgm_stream.xsb` and `bgm_stream.xwb` | Yes | The `Sound` folder of your game |
| `xma2encode.exe` | Only for small XMA files | Included in `DOA4ModManager.zip` |
| `vgmstream-cli.exe` | Only for songs that are not `.wav`, `.adx` or `.xma` | [vgmstream.org](https://vgmstream.org) |

`xma2encode.exe` belongs to Microsoft. It is part of the Xbox 360 development kit (XDK). You can also add music without it.

**Where to put the programs:** keep `xma2encode.exe` in the same folder as `DOA4ModManager.exe`, so the manager can find it. For vgmstream, extract it to a folder called `vgmstream` next to `DOA4ModManager.exe`.

You can also press **FILES...** in the Music tab and choose `xma2encode.exe` yourself.

## PCM or XMA?

Press **FORMAT** in the Music tab to change it.

- **PCM** works without any other program, but the music file is much larger.
- **XMA** makes small files, like the ones in the game. It needs `xma2encode.exe`.

## Add a song

1. Open the **Music** tab.
2. Press **ADD NEW SONG...** and choose your song. The game's own songs stay.
3. If the song should repeat from a certain point, press **LOOP...** and type the start and end in seconds.
4. Press **WHO PLAYS WHAT** and choose the song for each fighter.
5. Press **BUILD**. This makes a new `bgm_stream.xsb` and `bgm_stream.xwb` in your `DOA4Mods` folder.
6. If your mods are on the console, copy both files and `doa4lr.ini` to its `DOA4Mods` folder.
7. Restart the game.

On Rev 1 you can also choose the songs in the game, from the Music menu.

The original music files are not changed. To go back to the normal music, delete both `bgm_stream` files from the `DOA4Mods` folder.

## Problems

**The manager says a music file is not chosen**
- Press **FILES...** and choose the two files from the `Sound` folder of the game. Do not choose the ones in your `DOA4Mods` folder.

**My song cannot be opened**
- Convert it to `.wav`, or add vgmstream as explained above.

## The separate music tool

The source code also has the older music tool with its own window. It does the same job as the Music tab. You need Python 3 with NumPy:

```
python manager/doa4_music_gui.py
```
