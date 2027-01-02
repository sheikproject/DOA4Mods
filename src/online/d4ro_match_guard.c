/* DOA4 Crossplay Step 2 - Match packet guard, 0xFFB1 bundle unpacker, & 0xFFB4 desync check. */
#include "d4ro_match_guard.h"

#if defined(_M_PPCBE) || defined(_XBOX)
/* Xbox 360 XDK defines _WIN32 even on big-endian PPC32; force XXH big-endian explicitly! */
#define XXH_CPU_LITTLE_ENDIAN 0
#endif
#define XXH_VECTOR 0 /* XXH_SCALAR: pure C89, big-endian safe on Xbox 360 PPC32 */
#define XXH_INLINE_ALL
#define XXH_STATIC_LINKING_ONLY
#include "third_party/xxhash.h"

/* IEEE-754 float bit patterns for 1.0f..10.0f (used by LegalStart without float casts). */
static const d4_u32 k_start_delay_floats[10] = {
    0x3F800000u, /* 1.0f */
    0x40000000u, /* 2.0f */
    0x40400000u, /* 3.0f */
    0x40800000u, /* 4.0f */
    0x40A00000u, /* 5.0f */
    0x40C00000u, /* 6.0f */
    0x40E00000u, /* 7.0f */
    0x41000000u, /* 8.0f */
    0x41100000u, /* 9.0f */
    0x41200000u  /* 10.0f */
};

int d4_parse_input(const d4_u8 *d, size_t n, D4InputInfo *out)
{
    d4_u32 len, count, frame;
    if (!d || n < 53u) return 0;
    if (d[2] != 9u) return 0;
    if (d4_get_be16(d + 11) != 0u) return 0;
    len = (d4_u32)d4_get_be16(d);
    if (len < 23u || ((len - 23u) % 28u) != 0u) return 0;
    count = (len - 23u) / 28u;
    if (count < 1u || count > 4u) return 0;
    if (n != (size_t)len + 2u) return 0;
    frame = d4_get_be32(d + 21);
    if ((frame & 0x80000000u) != 0u) return 0;
    if (out) {
        out->match_id = d4_get_be64(d + 3);
        out->sender = d4_get_be64(d + 13);
        out->frame = frame;
    }
    return 1;
}

int d4_unpack_bundle(const d4_u8 *d, size_t n, D4UnpackedBundle *out)
{
    size_t count, pos, i;
    D4InputInfo primary;
    if (!d || !out || n < 4u) return 0;
    if (d4_get_be16(d) != D4_MAGIC_BUNDLE) return 0;
    if (d[2] != D4_BUNDLE_VER) return 0;
    count = (size_t)d[3];
    if (count == 0u || count > D4_MAX_BUNDLE_PIECES) return 0;
    pos = 4u;
    for (i = 0; i < count; i++) {
        size_t plen;
        if (n - pos < 2u) return 0;
        plen = (size_t)d4_get_be16(d + pos);
        pos += 2u;
        if (n - pos < plen) return 0;
        out->pieces[i].ptr = d + pos;
        out->pieces[i].len = plen;
        pos += plen;
    }
    if (pos != n) return 0;
    if (!d4_parse_input(out->pieces[0].ptr, out->pieces[0].len, &primary)) return 0;
    for (i = 1; i < count; i++) {
        D4InputInfo rep;
        if (!d4_parse_input(out->pieces[i].ptr, out->pieces[i].len, &rep)) return 0;
        if (rep.sender != primary.sender || rep.match_id != primary.match_id) return 0;
    }
    out->count = count;
    return 1;
}

int d4_is_pc_control_packet(const d4_u8 *d, size_t n)
{
    d4_u16 m;
    if (!d || n < 2u) return 0;
    m = d4_get_be16(d);
    return m == D4_MAGIC_READY || m == D4_MAGIC_RBCAP;
}

int d4_is_desync_packet(const d4_u8 *d, size_t n)
{
    return d != NULL && n >= 2u && d4_get_be16(d) == D4_MAGIC_DESYNC;
}

int d4_legal_start(const d4_u8 *d, size_t n)
{
    d4_u32 bits;
    size_t i;
    if (!d || n < 45u) return 0;
    if (d4_get_be32(d + 37) != 0x3F800000u) return 0; /* copy count must be 1.0f */
    bits = d4_get_be32(d + 41);
    for (i = 0; i < 10u; i++) {
        if (bits == k_start_delay_floats[i]) return 1;
    }
    return 0;
}

int d4_legal_ready_console(const d4_u8 *d, size_t n)
{
    d4_u32 word;
    if (!d || n < 26u || d[21] != 1u) return 1;
    word = d4_get_be32(d + 22);
    return word <= 10u; /* Stock 360 cannot decode 0x4631/0x4632 delay markers */
}

int d4_game_may_take(const d4_u8 *d, size_t n, d4_u32 nm_members, const d4_u64 nm_ids[4])
{
    d4_u32 frame, cap, i;
    D4InputInfo info;
    if (!d || n < 3u) return 1;
    if (d[2] == 8u) return d4_legal_ready_console(d, n);
    if (d[2] != 9u) return 1;
    if (n < 25u) return 0;
    frame = d4_get_be32(d + 21);
    if (frame == 0xFFFFFFFFu) return d4_legal_start(d, n);
    if ((frame & 0x80000000u) != 0u) return 1;
    if (!d4_parse_input(d, n, &info)) return 0;
    cap = nm_members < 4u ? nm_members : 4u;
    for (i = 0; i < cap; i++) {
        if (nm_ids[i] == info.sender) return 1;
    }
    return 0;
}

/* ---- 0xFFB4 live desync hash (exact match with rp_hash.cpp & rpo_desync.cpp) ---- */
static void mask_side_record(const d4_u8 src[D4_SIDE_LEN], d4_u8 dst[D4_SIDE_LEN])
{
    d4_u8 wall;
    memcpy(dst, src, D4_SIDE_LEN);
    /* WallContactAsFlag at +0x74 */
    wall = (d4_u8)(dst[0x74] | dst[0x75] | dst[0x76] | dst[0x77]);
    dst[0x74] = 0;
    dst[0x75] = 0;
    dst[0x76] = 0;
    dst[0x77] = wall ? 1u : 0u;
    /* Local-only model/slot bytes */
    dst[0x02] = 0;
    dst[0x21] = 0;
    dst[0x22] = 0;
}

d4_u32 d4_desync_match_key(d4_u64 match_id)
{
    return (d4_u32)match_id ^ ((d4_u32)(match_id >> 32) * 0x9E3779B1u);
}

d4_u64 d4_desync_pack_state(d4_u64 side0_h, d4_u64 side1_h, d4_u64 mt_h)
{
    return ((side0_h >> 43) << 43) | ((side1_h >> 43) << 22) | (mt_h >> 42);
}

d4_u64 d4_compute_fight_state_hash(const d4_u8 side0_raw[D4_SIDE_LEN],
                                   const d4_u8 side1_raw[D4_SIDE_LEN],
                                   const d4_u8 mt_raw[D4_MT_LEN])
{
    d4_u8 s0[D4_SIDE_LEN], s1[D4_SIDE_LEN];
    d4_u64 h0, h1, hm;
    mask_side_record(side0_raw, s0);
    mask_side_record(side1_raw, s1);
    h0 = (d4_u64)XXH3_64bits(s0, D4_SIDE_LEN);
    h1 = (d4_u64)XXH3_64bits(s1, D4_SIDE_LEN);
    hm = (d4_u64)XXH3_64bits(mt_raw, D4_MT_LEN);
    return d4_desync_pack_state(h0, h1, hm);
}

d4_u64 d4_xxh64_empty(void)
{
    return (d4_u64)XXH64("", 0u, 0u);
}

d4_u64 d4_xxh64_bytes(const void *data, size_t len, d4_u64 seed)
{
    return (d4_u64)XXH64(data, len, seed);
}

void d4_desync_pack(const D4DesyncCheck *c, d4_u8 out[D4_DESYNC_PACKET_BYTES])
{
    out[0] = 0xFFu;
    out[1] = 0xB4u;
    out[2] = 0x44u; /* 'D' */
    out[3] = 1u;    /* version 1 */
    d4_put_be32(out + 4, c->match_key);
    d4_put_be32(out + 8, c->tick);
    d4_put_be64(out + 12, c->state);
}

int d4_desync_parse(const d4_u8 *d, size_t n, D4DesyncCheck *out)
{
    d4_u32 tick;
    if (!d || !out || n != D4_DESYNC_PACKET_BYTES) return 0;
    if (d[0] != 0xFFu || d[1] != 0xB4u || d[2] != 0x44u || d[3] != 1u) return 0;
    tick = d4_get_be32(d + 8);
    if ((tick % D4_DESYNC_EVERY_TICKS) != 0u) return 0;
    out->match_key = d4_get_be32(d + 4);
    out->tick = tick;
    out->state = d4_get_be64(d + 12);
    return 1;
}

void d4_desync_watch_reset(D4DesyncWatch *w)
{
    memset(w, 0, sizeof *w);
}

void d4_desync_watch_note_ours(D4DesyncWatch *w, const D4DesyncCheck *c)
{
    if (!w || !c) return;
    if (w->ours_count > 0 && w->last_match != c->match_key) {
        d4_desync_watch_reset(w);
    }
    w->last_match = c->match_key;
    if (w->ours_count < 16u) {
        w->ours[w->ours_count++] = *c;
    } else {
        memmove(&w->ours[0], &w->ours[1], 15u * sizeof(D4DesyncCheck));
        w->ours[15] = *c;
    }
}

int d4_desync_watch_note_theirs(D4DesyncWatch *w, const D4DesyncCheck *theirs,
                                d4_u64 *ours_out, int *matched_out)
{
    size_t i;
    if (matched_out) *matched_out = 0;
    if (!w || !theirs) return 0;
    for (i = 0; i < w->ours_count; i++) {
        if (w->ours[i].match_key == theirs->match_key && w->ours[i].tick == theirs->tick) {
            if (ours_out) *ours_out = w->ours[i].state;
            w->compared++;
            if (w->ours[i].state == theirs->state) {
                w->diff_in_row = 0;
                if (matched_out) *matched_out = 1;
                return 0;
            }
            w->diff_in_row++;
            if (w->diff_in_row >= 2 && !w->alerted) {
                w->alerted = 1;
                return 1;
            }
            return 0;
        }
    }
    return 0;
}
