/* MUSIC / MODS labels for the main menu and their pages' titles: columns of the game's label
 * textures (spSelcmn.xpr images 3, 2, 5) copied inside them; made by tools/gen_music_label.py */
typedef struct { unsigned short sx, sy, w; } LabelPiece;   /* sy 0xFFFF: empty columns */
#define LABEL_H 32
#define LABEL_PITCH 512
#define LABEL_TEXELS 0x5C000  /* from the file start */
#define TITLE_H 28
#define TITLE_PITCH 1024
#define TITLE_TEXELS 0x14000  /* from the file start */
#define HEAD_H 28
#define HEAD_PITCH 512
#define HEAD_TEXELS 0xB4000  /* from the file start */
#define LABEL_CHECK 0x3C124
#define LABEL_CHECK_V 0x94
#define HEAD_CHECK 0x3CA4C
#define HEAD_CHECK_V 0x51
#define MUSIC_LABEL_W 127
#define MUSIC_LABEL_X 312
#define MUSIC_LABEL_Y 480
#define MUSIC_LABEL_DONE_X 375  /* a texel that is this once copied */
#define MUSIC_LABEL_DONE_Y 496
#define MUSIC_LABEL_DONE_V 0xC8
static const LabelPiece MUSIC_LABEL[11] = {{0, 0, 7}, {168, 416, 28}, {6, 224, 1}, {7, 224, 23}, {6, 0, 1}, {7, 0, 24}, {27, 32, 1}, {28, 32, 11}, {6, 480, 1}, {7, 480, 23}, {127, 0, 7}};
#define MODS_LABEL_W 115
#define MODS_LABEL_X 312
#define MODS_LABEL_Y 448
#define MODS_LABEL_DONE_X 369  /* a texel that is this once copied */
#define MODS_LABEL_DONE_Y 464
#define MODS_LABEL_DONE_V 0x94
static const LabelPiece MODS_LABEL[9] = {{0, 0, 7}, {168, 416, 28}, {52, 0, 1}, {53, 0, 23}, {130, 416, 1}, {131, 416, 23}, {291, 0, 1}, {292, 0, 24}, {127, 0, 7}};
#define GALLERY_LABEL_W 180
#define GALLERY_LABEL_X 312
#define GALLERY_LABEL_Y 416
#define GALLERY_LABEL_DONE_X 402  /* a texel that is this once copied */
#define GALLERY_LABEL_DONE_Y 432
#define GALLERY_LABEL_DONE_V 0xFE
static const LabelPiece GALLERY_LABEL[3] = {{0, 0, 7}, {306, 96, 166}, {127, 0, 7}};
#define MUSIC_TITLE_W 166
#define MUSIC_TITLE_X 0
#define MUSIC_TITLE_Y 226
#define MUSIC_TITLE_DONE_X 83  /* a texel that is this once copied */
#define MUSIC_TITLE_DONE_Y 240
#define MUSIC_TITLE_DONE_V 0xC0
static const LabelPiece MUSIC_TITLE[9] = {{2, 0, 41}, {0, 65535, 4}, {420, 84, 33}, {0, 65535, 4}, {172, 0, 33}, {0, 65535, 4}, {522, 0, 10}, {0, 65535, 4}, {312, 0, 33}};
#define MODS_TITLE_W 152
#define MODS_TITLE_X 180
#define MODS_TITLE_Y 226
#define MODS_TITLE_DONE_X 256  /* a texel that is this once copied */
#define MODS_TITLE_DONE_Y 240
#define MODS_TITLE_DONE_V 0xF6
static const LabelPiece MODS_TITLE[7] = {{2, 0, 41}, {0, 65535, 4}, {46, 0, 33}, {0, 65535, 4}, {82, 0, 33}, {0, 65535, 4}, {172, 0, 33}};
#define GALLERY_TITLE_W 261
#define GALLERY_TITLE_X 330
#define GALLERY_TITLE_Y 226
#define GALLERY_TITLE_DONE_X 478  /* a texel that is this once copied */
#define GALLERY_TITLE_DONE_Y 240
#define GALLERY_TITLE_DONE_V 0x72
static const LabelPiece GALLERY_TITLE[13] = {{573, 0, 34}, {0, 65535, 4}, {70, 84, 36}, {0, 65535, 4}, {244, 0, 31}, {0, 65535, 4}, {244, 0, 31}, {0, 65535, 4}, {208, 0, 33}, {0, 65535, 4}, {182, 84, 34}, {0, 65535, 4}, {107, 84, 38}};
#define MUSIC_HEAD_W 172
#define MUSIC_HEAD_X 336
#define MUSIC_HEAD_Y 364
#define MUSIC_HEAD_DONE_X 431  /* a texel that is this once copied */
#define MUSIC_HEAD_DONE_Y 378
#define MUSIC_HEAD_DONE_V 0xBE
static const LabelPiece MUSIC_HEAD[11] = {{0, 0, 42}, {80, 56, 32}, {0, 65535, 2}, {71, 84, 27}, {0, 65535, 2}, {42, 0, 27}, {0, 65535, 2}, {69, 56, 8}, {0, 65535, 2}, {42, 112, 27}, {0, 65535, 1}};
#define MODS_HEAD_W 162
#define MODS_HEAD_X 336
#define MODS_HEAD_Y 392
#define MODS_HEAD_DONE_X 417  /* a texel that is this once copied */
#define MODS_HEAD_DONE_Y 406
#define MODS_HEAD_DONE_V 0xF4
static const LabelPiece MODS_HEAD[9] = {{0, 0, 42}, {80, 56, 32}, {0, 65535, 2}, {97, 0, 27}, {0, 65535, 2}, {161, 476, 27}, {0, 65535, 2}, {42, 0, 27}, {0, 65535, 1}};
