"""Fixed facts of DOA4 and the doa4mods plugin (doa4mods.c), used by the mod manager."""

TESTING = False      # True: with parts that are not released yet

CHARS = {  # id: (name, file prefix); 22 and 23 cannot be picked in the game
    0: ('Zack', 'zac'), 1: ('Tina', 'tin'), 2: ('Jann Lee', 'jan'), 3: ('Ein', 'ein'), 4: ('Hayabusa', 'ryu'),
    5: ('Kasumi', 'kas'), 6: ('Gen Fu', 'gen'), 7: ('Helena', 'hel'), 8: ('Leon', 'leo'), 9: ('Bass', 'bas'),
    10: ('Kokoro', 'hak'), 11: ('Hayate', 'hyt'), 12: ('Lei Fang', 'lei'), 13: ('Ayane', 'aya'), 14: ('Eliot', 'boy'),
    15: ('La Mariposa', 'lis'), 16: ('Alpha-152', 'alp'), 17: ('Tengu', 'tng'), 18: ('Spartan-458', 'spa'),
    19: ('Brad Wong', 'bra'), 20: ('Christie', 'cri'), 21: ('Hitomi', 'kor'), 24: ('Bayman', 'bay')}
PREFIX = {p: i for i, (n, p) in CHARS.items()}
NPCS = {'rtm00': 'Muramasa', 'rtm01': 'Maria', 'rtm02': 'Announcer', 'rtm03': 'Miyako', 'rtm04': 'Casino guy'}

# costume folders on the disc with a real model, and the empty ones (IsPlaceholderPart)
PLACEHOLDER = set('''boy01 bra00 cri02 cri03 ein04 gen04 hak01 hak02 hak09 hak13 hak14 hak15 hak16 hak17 hak18 hak19
hel04 hyt04 jan04 kas07 kas08 kas09 kas99 kor04 lei00 lei03 lei04 lei07 lei08 lei09 spa07 tng01 zac03'''.split())
_COUNT = dict(aya=6, bas=4, bay=3, boy=5, bra=4, cri=7, ein=5, gen=5, hak=20, hel=7, hyt=5, jan=5, kas=10, kor=10,
              lei=13, leo=4, lis=5, rtm=5, ryu=4, spa=8, tin=6, tng=3, zac=5)
DISC = {'%s%02d' % (p, k) for p, n in _COUNT.items() for k in range(n)} | {'alp01'}
DISC -= PLACEHOLDER
# how many bodies and hairstyles DOA4 itself has of each fighter, and how many pairs of them it shows
LISTED = {0: (5, 4), 1: (6, 5), 2: (5, 4), 3: (5, 4), 4: (4, 4), 5: (31, 28), 6: (5, 4), 7: (7, 5), 8: (4, 4), 9: (4, 4), 10: (20, 7), 11: (5, 4), 12: (48, 70), 13: (6, 6), 14: (5, 4), 15: (10, 20), 16: (2, 2), 17: (3, 2), 18: (8, 7), 19: (4, 3), 20: (7, 4), 21: (10, 11), 22: (5, 1), 23: (31, 1), 24: (3, 3)}

# extra parts (hair) the game has: the choices offered per character; the first is the default
HAIR = {2: ['janAA'], 3: ['einAA'], 5: ['kasAA, kasBA, kasCA, kasDA', 'kasAA', 'kasBA', 'kasCA', 'kasDA'],
        7: ['helAA', 'helAA/helAB', 'helAA/helAC', 'helAA/helAD', 'helAA/helAE'],
        10: ['hakAA'] + ['hakAA/hakA' + c for c in 'BCDEFG'],
        12: ['lei%sA' % c for c in 'ABCDEFG'] + ['leiCA/leiC' + c for c in 'BCDEFG'],
        13: ['ayaAA'], 14: ['boyAA'], 15: ['lis%sA' % c for c in 'ABCDEF'], 20: ['criAA'], 21: ['korAA', 'korAA/korAB']}
# ... and what each costume is worn with (the costume lists at 82C5E738), in the game's order. The .tpr is
# often the same and only the .cat (after the /) is the costume's own
HAIR_OF = {
    'hel00': 'helAA', 'hel01': 'helAA/helAB', 'hel02': 'helAA/helAC', 'hel03': 'helAA/helAD', 'hel05': 'helAA/helAE', 'hel06': '',
    'hak00': 'hakAA', 'hak03': 'hakAA', 'hak04': 'hakAA/hakAB', 'hak05': 'hakAA/hakAC', 'hak06': 'hakAA/hakAD',
    'hak07': 'hakAA/hakAE', 'hak08': 'hakAA/hakAF', 'hak10': 'hakAA/hakAF', 'hak11': 'hakAA/hakAF', 'hak12': 'hakAA/hakAG',
    'lei01': 'leiAA, leiBA', 'lei02': 'leiGA, leiFA', 'lei05': 'leiEA, leiDA', 'kor06': 'korAA/korAB', 'aya05': '',
    'lis00': 'lisBA, lisAA', 'lis01': 'lisDA, lisAA', 'lis02': 'lisCA, lisAA', 'lis03': 'lisEA, lisAA', 'lis04': 'lisFA, lisAA'}
HAIR_OF.update({k: 'leiAA, leiBA, leiCA, leiCA/leiCB, leiCA/leiCC, leiCA/leiCD, leiCA/leiCE, leiCA/leiCF, leiCA/leiCG'
                for k in ('lei06', 'lei10', 'lei11', 'lei12')})


def hair_of(model, char):
    """the extra parts a costume is worn with in the game ('' = none)"""
    h = HAIR_OF.get((model or '').lower())
    return h if h is not None else HAIR.get(char, [''])[0]


def heads(char, model=None):
    """every single head the game has for a fighter; the ones the costume is worn with first"""
    out = [x.strip() for h in [hair_of(model, char)] + HAIR.get(char, []) for x in h.split(',')]
    return [h for h in dict.fromkeys(out) if h]


DISC_PARTS = {x.strip() for v in HAIR.values() for h in v for x in h.replace('/', ',').split(',')}

ALPHA = 16
TINT, AURA = (0.9, 1.0, 1.0), (0.1, 0.4, 0.3, 10.0)  # Alpha-152's own look

STAGES = {  # code: name, where its picture is (spStgW image, half) or None
    'HEL': ('Tritower Heliport', (3, 1)), 'KYO': ('Kyoto in Bloom (day)', (5, 1)), 'KYN': ('Kyoto in Bloom (night)', (10, 0)),
    'RN': ('Nassau Station', (9, 1)), 'AQU': ('Tatami', (10, 1)), 'MK': ('Seaside Market', (5, 0)),
    'NY': ('Ninja Hideout', (7, 1)), 'PRO': ('The D.W.A. Coliseum', (6, 0)), 'RAY': ('The Crash Club', (9, 0)),
    'SAF': ('Savannah Safari', (8, 0)), 'TC': ('DOATEC Great Hall', (4, 1)), 'TS': ('Temple on the Mountain', (7, 0)),
    'BO': ('Biolab Core', (3, 0)), 'BRI': ('Waterfall Valley', (8, 1)), 'CP': ("Gambler's Paradise", (6, 1)),
    'DS': ('Experimental Playground', (4, 0)), 'MK2': ('Seaside Market (below)', None), 'NY2': ('Ninja Hideout (below)', None),
    'TS2': ('Temple (below)', None), 'BAB': ('Cutscene: BAB', None), 'POL': ('Cutscene: opera', None),
    'DAN': ('Cutscene: DAN', None), 'TCR': ('Cutscene: TCR', None), 'KYR': ('Cutscene: KYR', None),
    'NEW': ('New stage', None)}
STAGE_NUMBER = {  # the game's own number of each stage
    'DS': 10, 'BO': 12, 'TC': 13, 'MK': 14, 'NY': 15, 'TS': 16, 'CP': 17, 'RN': 19, 'PRO': 20, 'KYO': 21, 'MK2': 22, 'AQU': 23,
    'SAF': 24, 'BRI': 26, 'POL': 28, 'NY2': 29, 'TS2': 30, 'KYN': 31, 'DAN': 35, 'RAY': 36, 'HEL': 37, 'BAB': 38, 'TCR': 40, 'KYR': 41}
STAGE_MAX = 0x2A3B800   # the biggest stage model on the disc: nothing larger is known to fit
SELECTABLE = [k for k, v in STAGES.items() if v[1]]
FREE_STAGES = ('MDL', 'GL1', 'WAL', 'WL2', 'LOB', 'ST', 'MT', 'SNW')  # need their own tpr and dat
STAGE_PRESETS = [  # ready-made entries: section name, keys (doa4lr.ini's own examples)
    ('stage_market_below', [('stage', 'MK2'), ('picture', 'MK')]), ('stage_temple_below', [('stage', 'TS2'), ('picture', 'TS')]),
    ('stage_hideout_below', [('stage', 'NY2'), ('picture', 'NY')]), ('stage_bab', [('stage', 'BAB'), ('picture', 'TC')]),
    ('opera', [('stage', 'POL'), ('picture', 'AQU')]), ('DAN', [('stage', 'DAN'), ('picture', 'HEL')]),
    ('TCR', [('stage', 'TCR'), ('picture', 'TC')]), ('KYR', [('stage', 'KYR'), ('picture', 'KYO')]),
    ('heliport_tina', [('stage', 'HEL'), ('story', '4 1')]), ('heliport_ayane', [('stage', 'HEL'), ('story', '7 13')]),
    ('heliport_helena', [('stage', 'HEL'), ('story', '6 7')]), ('doatec_burning', [('stage', 'TC'), ('story', '6 11')]),
    ('waterfall_story', [('stage', 'BRI'), ('variant', '1')])]
STAGE_PICTURE = {d['stage']: d['picture'] for d in (dict(k) for _, k in STAGE_PRESETS) if 'picture' in d}

# who has an own song: [bgm] key, name, the game's own cue (menu.c, BGM_KEY in doa4mods.c)
BGM = [('zack', 0), ('tina', 1), ('jannlee', 2), ('ein', 3), ('hayabusa', 4), ('kasumi', 5), ('genfu', 6), ('helena', 7),
       ('leon', 8), ('bass', 9), ('kokoro', 10), ('hayate', 11), ('leifang', 12), ('ayane', 13), ('eliot', 14), ('lamariposa', 15),
       ('alpha152', 16), ('tengu', 17), ('spartan458', 18), ('bradwong', 19), ('christie', 20), ('hitomi', 21), ('bayman', 24)]
BGM = [(k, CHARS[c][0], c) for k, c in BGM] + [('main_menu', 'Main menu', None), ('demo', 'Opening demo', None), ('training', 'Training', None), ('gallery', 'Gallery', None), ('mods', 'Mods', None)]
BGM += [(k + '_remix', n + ': Remix', c) for k, n, c in BGM if c is not None]     # what plays in The Crash Club

OPTIONS = [  # key, label, what it does, values
    ('hidden_costumes', 'Hidden costumes', "Adds costumes the game keeps hidden, such as Helena's opera dress and Kokoro's kimonos", '01'),
    ('alpha_select', 'Alpha-152 selectable', 'Lets you pick Alpha-152 on the character select screen', '01'),
    ('costume_rows', 'Costume rows', 'How many costumes the list on the select screen shows at once', [str(k) for k in range(1, 11)]),
    ('costume_tabs', 'Sort costumes by game', 'Costumes from DOA2 Ultimate, costumes from DOA3 and mods get their own lists on character select. Left and right change the list', '01'),
    ('skip_intro', 'Skip intro movie', 'The game starts without the Team Ninja movie', '01'),
    ('wet_fighters', 'Wet fighters', 'Water makes fighters shiny and darker until they dry', '01'),
    ('dirty_fighters', 'Dirty fighters', 'Falls leave dirt on the clothes and bruises on the skin. Water washes the dirt off', '01'),
    ('tag_all_stages', 'All stages in tag battles', 'Lets you use every stage in tag and team battles. Without it, only 3 can be used', '01'),
    ('keep_debris', 'Keep debris', 'Broken windows, boxes and branches stay on the ground during the fight', '01'),
    ('versus_music', 'Versus music', "Which song plays in versus: the game's playlist, player 1's song, player 2's song, or a random one", ['playlist', 'p1', 'p2', 'random']),
    ('trace', 'Detailed log', 'Only for finding problems: writes everything the game loads into doa4mods_log.txt', '01')]

MODEL_BUFFER, CAT_BUFFER, BODY_MAX, PART_MAX = 0x1400000, 0x400000, 0x1380000, 0x500000
