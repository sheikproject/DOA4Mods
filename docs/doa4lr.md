# doa4lr.ini guide

`doa4lr.ini` is the list of your mods. It goes in the `DOA4Mods` folder with the mod files.

- You do not need to create it. The plugin makes a new one the first time you start the game, and the mod manager makes one if it is missing.
- Each mod starts with a name in brackets, like `[my_costume]`. Every name must be different.
- Lines that start with `;` are ignored.
- Changes appear after you restart the game.
- If a setting name is misspelled, no mods are loaded. `doa4mods_log.txt` says which one is wrong.

## Costumes

```ini
[my_ayane]
char  = 13
tpr   = aya06.tpr
cat   = aya06.cat
extra = ayaAA
```

| Setting | What it is |
|---|---|
| `char` | The number of the character. See the table below |
| `tpr`, `cat` | The two files of the costume |
| `model` | Use this instead of `tpr` and `cat` to reuse a costume by its name, such as `kas01`. If the `DOA4Mods` folder has files with that name, they are used. If not, the ones from the game are |
| `extra` | One head or hair, such as `ayaAA` |
| `extra_tpr`, `extra_cat` | Your own files for the head or hair |
| `hair` | Several heads or hairstyles to choose from, separated by commas. Use it instead of `extra` |

### Several hairstyles

```ini
[kasumi_hair]
char  = 5
model = kas01
hair  = kasAA, kasBA, my_hair.tpr/my_hair.cat
```

For your own files, write the `.tpr`, then `/`, then the `.cat`.

### Heads with one .tpr and several .cat files

Four characters have heads that share one `.tpr` file and only change the `.cat` file:

| Character | `.tpr` | `.cat` files |
|---|---|---|
| Helena | helAA | helAA, helAB, helAC, helAD, helAE |
| Kokoro | hakAA | hakAA, hakAB, hakAC, hakAD, hakAE, hakAF, hakAG |
| Lei Fang | leiCA | leiCA, leiCB, leiCC, leiCD, leiCE, leiCF, leiCG |
| Hitomi | korAA | korAA, korAB |

Write the `.tpr` name, then `/`, then the `.cat` name. If both names are the same, write it once:

```ini
[helena_bows]
char  = 7
model = hel00
hair  = helAA, helAA/helAB, helAA/helAC, helAA/helAD, helAA/helAE
```

This also works with only one head: `hair = helAA/helAC`. Use `hair` for this, not `extra`.

### Characters

| Number | Character | Files | Heads and hair |
|---|---|---|---|
| 0 | Zack | zac | |
| 1 | Tina | tin | |
| 2 | Jann Lee | jan | janAA |
| 3 | Ein | ein | einAA |
| 4 | Hayabusa | ryu | |
| 5 | Kasumi | kas | kasAA, kasBA, kasCA, kasDA |
| 6 | Gen Fu | gen | |
| 7 | Helena | hel | helAA |
| 8 | Leon | leo | |
| 9 | Bass | bas | |
| 10 | Kokoro | hak | hakAA |
| 11 | Hayate | hyt | |
| 12 | Lei Fang | lei | leiAA to leiGA |
| 13 | Ayane | aya | ayaAA |
| 14 | Eliot | boy | boyAA |
| 15 | La Mariposa | lis | lisAA to lisFA |
| 16 | Alpha-152 | alp | |
| 17 | Tengu | tng | |
| 18 | Spartan-458 | spa | |
| 19 | Brad Wong | bra | |
| 20 | Christie | cri | criAA |
| 21 | Hitomi | kor | korAA |
| 24 | Bayman | bay | |

Characters with nothing in the last column cannot use `extra` or `hair`.

The [character list](characters.md) also has the names of all the costumes.

## Alpha-152's look

Any costume can use the transparent look of Alpha-152:

```ini
[ayane_ghost]
char       = 13
model      = aya00
extra      = ayaAA
alpha_look = 1
alpha_tint = 1.0 0.5 0.8
alpha_aura = 0.4 0.1 0.3 10
```

| Setting | What it is |
|---|---|
| `alpha_look` | `1` turns the look on |
| `alpha_tint` | Body color: red, green, blue |
| `alpha_aura` | Glow color: red, green, blue, and how strong it is. The normal strength is 10 |

It is easier to choose the colors in the Alpha Editor of the [mod manager](manager.md).

## Shine

Some costumes have `material` lines. They change the shine of its parts, and you do not need to write them by hand. To change the shine of a costume, use the Model Editor of the [mod manager](manager.md).

## Stages

```ini
[market_lower_floor]
stage   = MK2
picture = MK
```

| Setting | What it is |
|---|---|
| `stage` | The code of the stage |
| `picture` | The stage whose picture and name are shown on the stage select screen |
| `tpr`, `dat` | Your own stage files |
| `tag` | `1` also adds the stage to tag and team battles |
| `name` | The name shown on the stage select screen |
| `card` | The file with the stage's own name and picture. The mod manager makes it |
| `variant` | A Story mode version of the stage. For example, `TC` has 3, 5 and 6 |

Custom stages can have more settings, such as `count`, `grid`, `fence` or `water`. Copy those lines from the mod as they are.

| Code | Stage |
|---|---|
| HEL | Tritower Heliport |
| KYO | Kyoto in Bloom (day) |
| KYN | Kyoto in Bloom (night) |
| RN | Nassau Station |
| AQU | Tatami |
| MK, MK2 | Seaside Market, lower floor |
| NY, NY2 | Ninja Hideout, lower floor |
| TS, TS2 | Temple on the Mountain, lower floor |
| PRO | DWA Coliseum |
| RAY | Crash Club |
| SAF | Savannah Safari |
| TC | DOATEC Great Hall |
| BO | Biolab Core |
| BRI | Waterfall Valley |
| CP | Gambler's Paradise |
| DS | Experimental Playground |
| BAB, POL, DAN, TCR, KYR | Story mode only |

`POL`, `DAN`, `TCR` and `KYR` have no walls. The floor is flat and never ends.

## Settings

These go under `[options]`. On Rev 1 you can also change them in the game, in Settings > Game > Others.

```ini
[options]
hidden_costumes = 1
alpha_select    = 1
```

| Setting | What it does |
|---|---|
| `hidden_costumes` | `1` adds the costumes that are on the disc but cannot normally be picked |
| `alpha_select` | `1` adds Alpha-152 to the character select screen. She takes the place of Random, and Random moves to the last slot |
| `tag_all_stages` | `1` allows every stage in tag and team battles |
| `keep_debris` | `1` keeps broken pieces of the stage on the floor |
| `costume_tabs` | `0` shows all costumes in one list. If it is `1` or missing, each game has its own list |
| `skip_intro` | `1` skips the intro movie |
| `wet_fighters` | `1` makes fighters wet when they touch water. They look shiny and darker until they dry |
| `dirty_fighters` | With `1`, each fall leaves some dirt on the clothes and bruises or scrapes on the skin. Water washes the dirt off. Fighters are clean again in the next match |
| `costume_rows` | How many costumes the list shows at once, from 1 to 10 |
| `versus_music` | Whose song plays in versus: `playlist`, `p1`, `p2` or `random` |
| `trace` | `1` writes more details to `doa4mods_log.txt`. Only needed to find a problem |

## Music

On Rev 1, choose the song of each character in the Music menu. The game saves your choices under `[bgm]`. A name with `_remix`, for example `kasumi_remix`, is the song for The Crash Club.

To use custom songs, put `bgm_stream.xsb` and `bgm_stream.xwb` in the `DOA4Mods` folder. You need both files. The [music guide](music.md) explains how to make them.
