# Character IDs

Use these numbers for `char` in `doa4lr.ini`. For example, `char = 13` is Ayane.

| ID | Character | File name starts with |
|---|---|---|
| 0 | Zack | `zac` |
| 1 | Tina | `tin` |
| 2 | Jann Lee | `jan` |
| 3 | Ein | `ein` |
| 4 | Hayabusa | `ryu` |
| 5 | Kasumi | `kas` |
| 6 | Gen Fu | `gen` |
| 7 | Helena | `hel` |
| 8 | Leon | `leo` |
| 9 | Bass | `bas` |
| 10 | Kokoro | `hak` |
| 11 | Hayate | `hyt` |
| 12 | Lei Fang | `lei` |
| 13 | Ayane | `aya` |
| 14 | Eliot | `boy` |
| 15 | La Mariposa | `lis` |
| 16 | Alpha-152 | `alp` |
| 17 | Tengu | `tng` |
| 18 | Spartan-458 | `spa` |
| 19 | Brad Wong | `bra` |
| 20 | Christie | `cri` |
| 21 | Hitomi | `kor` |
| 24 | Bayman | `bay` |

IDs 22 and 23 are used by the game for NPCs and a copy of Kasumi. They cannot be selected, so do not use them for new costumes.

## Costumes and heads in the game

Use the costume names with `model`, and the head names with `extra` or `hair`.

| Character | Costumes | Heads and hair |
|---|---|---|
| Zack | zac00, zac01, zac02, zac04 | - |
| Tina | tin00, tin01, tin02, tin03, tin04, tin05 | - |
| Jann Lee | jan00, jan01, jan02, jan03 | janAA |
| Ein | ein00, ein01, ein02, ein03 | einAA |
| Hayabusa | ryu00, ryu01, ryu02, ryu03 | - |
| Kasumi | kas00, kas01, kas02, kas03, kas04, kas05, kas06 | kasAA, kasBA, kasCA, kasDA |
| Gen Fu | gen00, gen01, gen02, gen03 | - |
| Helena | hel00, hel01, hel02, hel03, hel05, hel06 | helAA |
| Leon | leo00, leo01, leo02, leo03 | - |
| Bass | bas00, bas01, bas02, bas03 | - |
| Kokoro | hak00, hak03, hak04, hak05, hak06, hak07, hak08, hak10, hak11, hak12 | hakAA |
| Hayate | hyt00, hyt01, hyt02, hyt03 | - |
| Lei Fang | lei01, lei02, lei05, lei06, lei10, lei11, lei12 | leiAA, leiBA, leiCA, leiDA, leiEA, leiFA, leiGA |
| Ayane | aya00, aya01, aya02, aya03, aya04, aya05 | ayaAA |
| Eliot | boy00, boy02, boy03, boy04 | boyAA |
| La Mariposa | lis00, lis01, lis02, lis03, lis04 | lisAA, lisBA, lisCA, lisDA, lisEA, lisFA |
| Alpha-152 | alp01 | - |
| Tengu | tng00, tng02 | - |
| Spartan-458 | spa00, spa01, spa02, spa03, spa04, spa05, spa06 | - |
| Brad Wong | bra01, bra02, bra03 | - |
| Christie | cri00, cri01, cri04, cri05, cri06 | criAA |
| Hitomi | kor00, kor01, kor02, kor03, kor05, kor06, kor07, kor08, kor09 | korAA |
| Bayman | bay00, bay01, bay02 | - |

Characters with `-` in the last column have their head as part of the costume. They cannot use `extra` or `hair`.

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

## NPC models

These models can be used with any character: `rtm00`, `rtm01`, `rtm02`, `rtm03`, `rtm04`.

```ini
[zack_npc]
char  = 0
model = rtm00
```

See the [doa4lr.ini guide](doa4lr.md) for all the settings.
