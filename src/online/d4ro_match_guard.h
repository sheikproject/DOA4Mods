/* DOA4 Crossplay Step 2 - Match packet guard, 0xFFB1 bundle unpacker, & 0xFFB4 desync check.
 * Plain C89 matching src/retail/rpo_match.cpp, rp_hash.cpp, and rpo_desync.cpp byte-for-byte.
 */
#ifndef D4RO_MATCH_GUARD_H
#define D4RO_MATCH_GUARD_H

#include "d4ro_types.h"

#define D4_MAGIC_BUNDLE        0xFFB1u
#define D4_MAGIC_READY         0xFFB2u
#define D4_MAGIC_RBCAP         0xFFB3u
#define D4_MAGIC_DESYNC        0xFFB4u
#define D4_BUNDLE_VER          1u
#define D4_MAX_BUNDLE_PIECES   5u
#define D4_DESYNC_PACKET_BYTES 20u
#define D4_DESYNC_EVERY_TICKS  30u

/* Verified Rev 1 addresses matching rp_hash.h */
#define D4_ADDR_SIDE0          0x83033B40u
#define D4_ADDR_SIDE1          0x83033BDCu
#define D4_SIDE_LEN            0x78u
#define D4_ADDR_MT_MAIN        0x833F7600u
#define D4_MT_LEN              2504u
#define D4_ADDR_NETMATCH       0x830C1CB0u

typedef struct {
    d4_u64 match_id;
    d4_u64 sender;
    d4_u32 frame;
} D4InputInfo;

typedef struct {
    const d4_u8 *ptr;
    size_t       len;
} D4Slice;

typedef struct {
    D4Slice pieces[D4_MAX_BUNDLE_PIECES];
    size_t  count; /* 1..5: piece[0] is primary, pieces[1..count-1] are repeats oldest-first */
} D4UnpackedBundle;

typedef struct {
    d4_u32 match_key;
    d4_u32 tick;
    d4_u64 state;
} D4DesyncCheck;

/* Returns 1 if d is a valid plain DOA4 type-9 input packet (53, 81, 109, or 137 bytes). */
int d4_parse_input(const d4_u8 *d, size_t n, D4InputInfo *out);

/* Unpacks a 0xFFB1 input bundle. Returns 1 on valid bundle, 0 on malformed. */
int d4_unpack_bundle(const d4_u8 *d, size_t n, D4UnpackedBundle *out);

/* Returns 1 if d is a PC-only control packet (0xFFB2 ready or 0xFFB3 rbcap) to drop. */
int d4_is_pc_control_packet(const d4_u8 *d, size_t n);

/* Returns 1 if d is a 0xFFB4 desync digest packet. */
int d4_is_desync_packet(const d4_u8 *d, size_t n);

/* Guard matching src/retail/rpo_match.cpp GameMayTake + LegalStart + LegalReady.
 * Note: On Xbox 360, LegalReady rejects delay markers (> 10) too so a stock console
 * never takes an out-of-bounds wish value. */
int d4_legal_start(const d4_u8 *d, size_t n);
int d4_legal_ready_console(const d4_u8 *d, size_t n);
int d4_game_may_take(const d4_u8 *d, size_t n, d4_u32 nm_members, const d4_u64 nm_ids[4]);

/* ---- 0xFFB4 live desync hash (XXH3_64bits, matching rp_hash.cpp & rpo_desync.cpp) ---- */
d4_u32 d4_desync_match_key(d4_u64 match_id);
d4_u64 d4_desync_pack_state(d4_u64 side0_h, d4_u64 side1_h, d4_u64 mt_h);
d4_u64 d4_compute_fight_state_hash(const d4_u8 side0_raw[D4_SIDE_LEN],
                                   const d4_u8 side1_raw[D4_SIDE_LEN],
                                   const d4_u8 mt_raw[D4_MT_LEN]);
d4_u64 d4_xxh64_empty(void);
d4_u64 d4_xxh64_bytes(const void *data, size_t len, d4_u64 seed);
void   d4_desync_pack(const D4DesyncCheck *c, d4_u8 out[D4_DESYNC_PACKET_BYTES]);
int    d4_desync_parse(const d4_u8 *d, size_t n, D4DesyncCheck *out);

/* Lightweight desync comparator (16-slot ring of own ticks vs remote peer ticks). */
typedef struct {
    D4DesyncCheck ours[16];
    size_t        ours_count;
    d4_u32        last_match;
    d4_u32        compared;
    int           diff_in_row;
    int           alerted;
} D4DesyncWatch;

void d4_desync_watch_reset(D4DesyncWatch *w);
void d4_desync_watch_note_ours(D4DesyncWatch *w, const D4DesyncCheck *c);
/* Returns 1 on confirmed desync (2 consecutive mismatched ticks), 0 otherwise.
 * Sets *ours_out when a matching tick was compared. */
int  d4_desync_watch_note_theirs(D4DesyncWatch *w, const D4DesyncCheck *theirs,
                                 d4_u64 *ours_out, int *matched_out);

#endif /* D4RO_MATCH_GUARD_H */
