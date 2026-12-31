/* The game's finished picture in memory: a texture header's fetch words (from its dword 4) and its lines as ARGB. PH_READ(at)
 * gives the dword at a place, as the console reads it. Used by photo.c and by the PC Recomp's bridge (plugin\recomp\web.h). */
typedef struct { DWORD f4, f5, w, h, pitch; } PhPic;
static PhPic s_pic;
static void PhSet(DWORD f4, DWORD f5, DWORD f6)
{
    s_pic.f4 = f4, s_pic.f5 = f5, s_pic.w = (f6 & 0x1FFF) + 1, s_pic.h = (f6 >> 13 & 0x1FFF) + 1, s_pic.pitch = (f4 >> 22 & 0x1FF) * 32;
}
/* where a pixel is in a tiled texture of 4 bytes a pixel, in dwords */
static DWORD PhTiled(DWORD x, DWORD y)
{
    DWORD micro = ((x & 7) + ((y & 6) << 2)) << 2, off;
    off = (((x >> 5) + (y >> 5) * (s_pic.pitch >> 5)) << 9) + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << 5) + ((y & 1) << 4);
    return (((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> 2;
}
static DWORD PhAt(DWORD x, DWORD y) { return s_pic.f4 >> 31 ? PhTiled(x, y) : y * s_pic.pitch + x; }
static void PhLine(int y, DWORD *to)
{
    DWORD x, f = s_pic.f5 & 63, order = s_pic.f5 >> 6 & 3;     /* the byte order: the picture for the TV has 0, lowest first */
    for (x = 0; x < s_pic.w; x++) {
        DWORD c = PH_READ(PhAt(x, (DWORD)y));
        if (order < 2) c = (c >> 8 & 0xFF00FF) | (c & 0xFF00FF) << 8;
        if (order == 0 || order == 3) c = c >> 16 | c << 16;
        to[x] = f == 6 ? c : (c >> 2 & 255) << 16 | (c >> 12 & 255) << 8 | (c >> 22 & 255);     /* 10 bits a color, red lowest */
    }
}
