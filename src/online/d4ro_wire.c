/* DOA4 Crossplay Step 2 - D4RO / D4RM wire codec & address helpers (plain C89). */
#include "d4ro_wire.h"
#include "d4ro_crypto.h"

/* ---- Player number <-> XUID / game address / XNADDR ---- */
int d4_valid_number(d4_u32 n)
{
    d4_u32 low = n & 0xFFu;
    return n <= D4_MAX_NUMBER && low != 0u && low != 0xFFu;
}

d4_u64 d4_xuid_of(d4_u32 n)
{
    return D4_XUID_BASE + (d4_u64)n;
}

int d4_number_of_xuid(d4_u64 xuid, d4_u32 *out)
{
    d4_u32 n;
    if (xuid < D4_XUID_BASE || (xuid - D4_XUID_BASE) > (d4_u64)D4_MAX_NUMBER) return 0;
    n = (d4_u32)(xuid - D4_XUID_BASE);
    if (!d4_valid_number(n)) return 0;
    if (out) *out = n;
    return 1;
}

d4_u32 d4_game_addr_of(d4_u32 n)
{
    return D4_GAME_NET | (n & 0x00FFFFFFu);
}

int d4_number_of_game_addr(d4_u32 addr, d4_u32 *out)
{
    d4_u32 n;
    if ((addr & 0xFF000000u) != D4_GAME_NET) return 0;
    n = addr & 0x00FFFFFFu;
    if (!d4_valid_number(n)) return 0;
    if (out) *out = n;
    return 1;
}

void d4_xnaddr_of(d4_u32 n, d4_u8 out36[36])
{
    d4_u32 a = d4_game_addr_of(n);
    memset(out36, 0, 36);
    d4_put_be32(out36 + 0, a);               /* ina */
    d4_put_be32(out36 + 4, a);               /* inaOnline */
    d4_put_be16(out36 + 8, D4_GAME_PORT);    /* wPortOnline */
    out36[10] = 0x02u;                       /* abEnet = 02 44 34 b2 b1 b0 */
    out36[11] = 0x44u;
    out36[12] = 0x34u;
    out36[13] = (d4_u8)((n >> 16) & 0xFFu);
    out36[14] = (d4_u8)((n >> 8) & 0xFFu);
    out36[15] = (d4_u8)(n & 0xFFu);
    d4_put_be32(out36 + 16, n);              /* abOnline */
    out36[32] = 1u;                          /* platform type Xbox 360 */
}

int d4_number_of_xnaddr(const d4_u8 xnaddr[36], d4_u32 *out)
{
    d4_u32 ina = d4_get_be32(xnaddr);
    d4_u32 n = 0;
    d4_u8 want[36];
    if (!d4_number_of_game_addr(ina, &n)) return 0;
    d4_xnaddr_of(n, want);
    if (memcmp(want, xnaddr, 36) != 0) return 0;
    if (out) *out = n;
    return 1;
}

/* ---- Sorted key-value Record ---- */
void d4_record_clear(D4Record *r)
{
    r->count = 0;
}

int d4_record_set(D4Record *r, const char *key, const char *val)
{
    size_t klen, vlen, i, pos;
    if (!r || !key || !val) return 0;
    klen = strlen(key);
    vlen = strlen(val);
    if (klen == 0 || klen >= sizeof r->pairs[0].key || vlen >= sizeof r->pairs[0].val) return 0;

    for (i = 0; i < r->count; i++) {
        int cmp = strcmp(r->pairs[i].key, key);
        if (cmp == 0) {
            memcpy(r->pairs[i].val, val, vlen + 1);
            return 1;
        }
        if (cmp > 0) break;
    }
    if (r->count >= D4_MAX_RECORD_PAIRS) return 0;
    pos = i;
    for (i = r->count; i > pos; i--) {
        r->pairs[i] = r->pairs[i - 1];
    }
    memcpy(r->pairs[pos].key, key, klen + 1);
    memcpy(r->pairs[pos].val, val, vlen + 1);
    r->count++;
    return 1;
}

const char *d4_record_get(const D4Record *r, const char *key)
{
    size_t i;
    if (!r || !key) return NULL;
    for (i = 0; i < r->count; i++) {
        if (strcmp(r->pairs[i].key, key) == 0) return r->pairs[i].val;
    }
    return NULL;
}

size_t d4_record_encode(const D4Record *r, d4_u8 *out, size_t cap)
{
    size_t pos = 0, i;
    if (!r || !out || cap < 2u || r->count > D4_MAX_RECORD_PAIRS) return 0;
    d4_put_le16(out, (d4_u16)r->count);
    pos = 2;
    for (i = 0; i < r->count; i++) {
        size_t kl = strlen(r->pairs[i].key);
        size_t vl = strlen(r->pairs[i].val);
        if (kl > 255u || vl > D4_MAX_RECORD) return 0;
        if (pos + 1u + kl + 2u + vl > cap || pos + 1u + kl + 2u + vl > D4_MAX_RECORD) return 0;
        out[pos++] = (d4_u8)kl;
        memcpy(out + pos, r->pairs[i].key, kl);
        pos += kl;
        d4_put_le16(out + pos, (d4_u16)vl);
        pos += 2;
        memcpy(out + pos, r->pairs[i].val, vl);
        pos += vl;
    }
    return pos;
}

int d4_record_decode(const d4_u8 *buf, size_t len, D4Record *out)
{
    size_t pos = 0, n, i;
    if (!buf || !out || len < 2u || len > D4_MAX_RECORD) return 0;
    d4_record_clear(out);
    n = (size_t)d4_get_le16(buf);
    pos = 2;
    if (n > D4_MAX_RECORD_PAIRS) return 0;
    for (i = 0; i < n; i++) {
        size_t kl, vl;
        char kbuf[33], vbuf[128];
        if (len - pos < 1u) return 0;
        kl = buf[pos++];
        if (len - pos < kl + 2u) return 0;
        vl = (size_t)d4_get_le16(buf + pos + kl);
        if (len - pos - kl - 2u < vl) return 0;
        if (kl > 0 && kl < sizeof kbuf && vl < sizeof vbuf) {
            memcpy(kbuf, buf + pos, kl);
            kbuf[kl] = '\0';
            memcpy(vbuf, buf + pos + kl + 2u, vl);
            vbuf[vl] = '\0';
            if (d4_record_get(out, kbuf) != NULL) return 0; /* duplicate key */
            d4_record_set(out, kbuf, vbuf);
        }
        pos += kl + 2u + vl;
    }
    return pos == len;
}

/* ---- Reader helper ---- */
typedef struct {
    const d4_u8 *b;
    size_t       n;
    size_t       off;
    int          ok;
} D4Rd;

static void rd_init(D4Rd *r, const d4_u8 *b, size_t n)
{
    r->b = b; r->n = n; r->off = 0; r->ok = 1;
}

static const d4_u8 *rd_take(D4Rd *r, size_t k)
{
    const d4_u8 *p;
    if (!r->ok || k > r->n - r->off) {
        r->ok = 0;
        return NULL;
    }
    p = r->b + r->off;
    r->off += k;
    return p;
}

static d4_u8 rd_u8(D4Rd *r)
{
    const d4_u8 *p = rd_take(r, 1);
    return p ? p[0] : 0u;
}

static d4_u16 rd_u16(D4Rd *r)
{
    const d4_u8 *p = rd_take(r, 2);
    return p ? d4_get_le16(p) : 0u;
}

static d4_u32 rd_u32(D4Rd *r)
{
    const d4_u8 *p = rd_take(r, 4);
    return p ? d4_get_le32(p) : 0u;
}

static d4_u64 rd_u64(D4Rd *r)
{
    const d4_u8 *p = rd_take(r, 8);
    return p ? d4_get_le64(p) : 0u;
}

static void rd_skip_props(D4Rd *r)
{
    size_t n = (size_t)rd_u8(r);
    if (!r->ok || n > 64u) { r->ok = 0; return; }
    rd_take(r, n * 12u); /* u16 prop_id + u8 op + u8 type + 8 raw */
}

static void rd_skip_views(D4Rd *r)
{
    size_t n = (size_t)rd_u8(r), i;
    for (i = 0; i < n && r->ok; i++) {
        rd_u32(r); /* view_id */
        rd_skip_props(r);
    }
}

static void rd_skip_boards(D4Rd *r)
{
    size_t nb = (size_t)rd_u8(r), i;
    for (i = 0; i < nb && r->ok; i++) {
        size_t nr, j;
        rd_u32(r); /* view_id */
        rd_u16(r); /* rating_prop */
        rd_u32(r); /* total */
        nr = (size_t)rd_u8(r);
        if (!r->ok || nr > 10u) { r->ok = 0; return; }
        for (j = 0; j < nr && r->ok; j++) {
            size_t nl;
            rd_u32(r); /* rank */
            rd_u64(r); /* xuid */
            nl = (size_t)rd_u8(r);
            if (!r->ok || nl > D4_MAX_NAME) { r->ok = 0; return; }
            rd_take(r, nl);
            rd_skip_props(r);
        }
    }
}

/* ---- TCP Framing ---- */
size_t d4_frame_pack(const d4_u8 *key32, d4_u8 dir, d4_u8 type, d4_u32 seq,
                     const d4_u8 *body, size_t body_len, d4_u8 *out, size_t out_cap)
{
    size_t total;
    if (!out || body_len > D4_MAX_FRAME_BODY) return 0;
    total = 4u + D4_FRAME_OVERHEAD + body_len;
    if (out_cap < total) return 0;
    d4_put_le32(out, (d4_u32)(D4_FRAME_OVERHEAD + body_len));
    out[4] = type;
    d4_put_le32(out + 5, seq);
    if (body && body_len > 0) memcpy(out + 9, body, body_len);
    d4_frame_mac(key32, dir, type, seq, body, body_len, out + 9 + body_len);
    return total;
}

int d4_frame_unpack(const d4_u8 *key32, d4_u8 dir, d4_u32 want_seq,
                    const d4_u8 *frame, size_t frame_len,
                    d4_u8 *type_out, d4_u32 *seq_out,
                    const d4_u8 **body_out, size_t *body_len_out)
{
    d4_u32 len, seq;
    d4_u8 type;
    const d4_u8 *body;
    size_t blen;
    d4_u8 want_mac[16];

    if (!frame || frame_len < 4u + D4_FRAME_OVERHEAD) return 0;
    len = d4_get_le32(frame);
    if (len < D4_FRAME_OVERHEAD || len > D4_MAX_FRAME || (size_t)len != frame_len - 4u) return 0;
    type = frame[4];
    seq = d4_get_le32(frame + 5);
    blen = (size_t)len - D4_FRAME_OVERHEAD;
    body = frame + 9;
    d4_frame_mac(key32, dir, type, seq, body, blen, want_mac);
    if (!d4_ct_equal(want_mac, frame + frame_len - 16u, 16u)) return 0;
    if (seq != want_seq) return 0;

    if (type_out) *type_out = type;
    if (seq_out) *seq_out = seq;
    if (body_out) *body_out = body;
    if (body_len_out) *body_len_out = blen;
    return 1;
}

/* ---- TCP Body Encoders ---- */
size_t d4_enc_hello(const char *build_id, const d4_u8 client_eph[32], const d4_u8 client_nonce[16],
                    d4_u8 *out, size_t cap)
{
    size_t blen, pos = 0;
    if (!build_id || !out) return 0;
    blen = strlen(build_id);
    if (blen > D4_MAX_BUILD_ID || cap < 4u + 2u + 1u + blen + 32u + 16u) return 0;
    d4_put_le32(out + pos, D4_MAGIC_TCP); pos += 4;
    d4_put_le16(out + pos, D4_PROTO_VER); pos += 2;
    out[pos++] = (d4_u8)blen;
    memcpy(out + pos, build_id, blen); pos += blen;
    memcpy(out + pos, client_eph, 32); pos += 32;
    memcpy(out + pos, client_nonce, 16); pos += 16;
    return pos;
}

size_t d4_enc_signin(const d4_u8 pubkey[32], const char *name, const d4_u8 sig[64],
                     d4_u8 *out, size_t cap)
{
    size_t nlen, pos = 0;
    if (!name || !out) return 0;
    nlen = strlen(name);
    if (nlen > D4_MAX_NAME || cap < 32u + 1u + nlen + 1u + 32u + 64u) return 0;
    memcpy(out + pos, pubkey, 32); pos += 32;
    out[pos++] = (d4_u8)nlen;
    memcpy(out + pos, name, nlen); pos += nlen;
    out[pos++] = 0u; /* has_fp = 0 */
    memset(out + pos, 0, 32); pos += 32; /* fp[32] = 0 */
    memcpy(out + pos, sig, 64); pos += 64;
    return pos;
}

size_t d4_enc_room_create(const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                          const d4_u8 *record, size_t record_len,
                          const d4_u8 *qos, size_t qos_len,
                          d4_u8 *out, size_t cap)
{
    size_t pos = 0;
    if (!out || record_len > D4_MAX_RECORD || qos_len > D4_MAX_QOS) return 0;
    if (cap < 8u + 1u + 1u + 1u + 16u + 2u + record_len + 2u + qos_len) return 0;
    memcpy(out + pos, sid, 8); pos += 8;
    out[pos++] = pub_slots;
    out[pos++] = priv_slots;
    out[pos++] = 0u; /* has_token = 0 */
    memset(out + pos, 0, 16); pos += 16;
    d4_put_le16(out + pos, (d4_u16)record_len); pos += 2;
    if (record && record_len > 0) { memcpy(out + pos, record, record_len); pos += record_len; }
    d4_put_le16(out + pos, (d4_u16)qos_len); pos += 2;
    if (qos && qos_len > 0) { memcpy(out + pos, qos, qos_len); pos += qos_len; }
    return pos;
}

size_t d4_enc_room_claim(const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                         const d4_u8 *record, size_t record_len,
                         const d4_u8 *qos, size_t qos_len,
                         d4_u8 *out, size_t cap)
{
    /* Matches server/internal/wire/tcp.go RoomClaim.encode / UnmarshalRoomClaim:
     * sid[8] | public_slots(u8) | private_slots(u8) | blob16(record) | blob16(qos). */
    size_t pos = 0u;
    if (!out || !sid || record_len > D4_MAX_RECORD || qos_len > D4_MAX_QOS) return 0u;
    if (cap < 8u + 1u + 1u + 2u + record_len + 2u + qos_len) return 0u;
    memcpy(out + pos, sid, 8u); pos += 8u;
    out[pos++] = pub_slots;
    out[pos++] = priv_slots;
    d4_put_le16(out + pos, (d4_u16)record_len); pos += 2u;
    if (record && record_len > 0u) { memcpy(out + pos, record, record_len); pos += record_len; }
    d4_put_le16(out + pos, (d4_u16)qos_len); pos += 2u;
    if (qos && qos_len > 0u) { memcpy(out + pos, qos, qos_len); pos += qos_len; }
    return pos;
}

size_t d4_enc_match_start(const d4_u8 sid[8], d4_u32 match_seq,
                          d4_u8 track, d4_u8 mode, d4_u8 rounds,
                          const d4_u64 *team_a, size_t team_a_count,
                          const d4_u64 *team_b, size_t team_b_count,
                          d4_u8 *out, size_t cap)
{
    /* Matches server/internal/wire/tcp.go MatchStart.encode / UnmarshalMatchStart. */
    size_t need, pos = 0u, i;
    if (!out || !sid || !team_a || !team_b) return 0u;
    if (team_a_count < 1u || team_a_count > D4_MAX_TEAM_PLAYERS) return 0u;
    if (team_b_count < 1u || team_b_count > D4_MAX_TEAM_PLAYERS) return 0u;
    need = 8u + 4u + 3u + 1u + team_a_count * 8u + 1u + team_b_count * 8u;
    if (cap < need) return 0u;

    memcpy(out + pos, sid, 8u); pos += 8u;
    d4_put_le32(out + pos, match_seq); pos += 4u;
    out[pos++] = track;
    out[pos++] = mode;
    out[pos++] = rounds;
    out[pos++] = (d4_u8)team_a_count;
    for (i = 0u; i < team_a_count; i++) {
        d4_put_le64(out + pos, team_a[i]);
        pos += 8u;
    }
    out[pos++] = (d4_u8)team_b_count;
    for (i = 0u; i < team_b_count; i++) {
        d4_put_le64(out + pos, team_b[i]);
        pos += 8u;
    }
    return pos;
}

size_t d4_enc_match_result(const d4_u8 sid[8], d4_u32 match_seq, d4_u8 outcome,
                           d4_u8 *out, size_t cap)
{
    /* Matches server/internal/wire/tcp.go MatchResult.encode / UnmarshalMatchResult. */
    if (!out || !sid || cap < 13u) return 0u;
    if (outcome < D4_MATCH_OUTCOME_TEAM_A_WIN || outcome > D4_MATCH_OUTCOME_FORFEIT_BY_SELF) return 0u;
    memcpy(out + 0, sid, 8u);
    d4_put_le32(out + 8, match_seq);
    out[12] = outcome;
    return 13u;
}

d4_u8 d4_build_match_outcome(d4_u8 local_team, int local_won, int draw,
                             int forfeit_by_other, int forfeit_by_self)
{
    /* Exact C89 port of src/retail/rpo_economy.cpp BuildMatchOutcome. */
    if (local_team > 1u) return 0u;
    if (forfeit_by_self) return D4_MATCH_OUTCOME_FORFEIT_BY_SELF;
    if (forfeit_by_other) return D4_MATCH_OUTCOME_FORFEIT_BY_OTHER;
    if (draw) return D4_MATCH_OUTCOME_DRAW;
    if (local_team == 0u) {
        return local_won ? D4_MATCH_OUTCOME_TEAM_A_WIN : D4_MATCH_OUTCOME_TEAM_B_WIN;
    }
    return local_won ? D4_MATCH_OUTCOME_TEAM_B_WIN : D4_MATCH_OUTCOME_TEAM_A_WIN;
}

int d4_should_update_migrated_host_addr(const d4_u8 *pkt, size_t pkt_len,
                                        d4_u32 from_in_addr, d4_u64 current_sid_be,
                                        d4_u32 is_host, d4_u32 in_session,
                                        d4_u32 substate, d4_u32 session_state)
{
    /* Exact C89 port of src/retail/rpo_match.cpp ShouldUpdateMigratedHostAddr. */
    d4_u32 hdr_len;
    size_t expected_len;
    if (!pkt || from_in_addr == 0u || pkt_len < 58u) return 0;
    if (pkt[2] != 12u) return 0;
    hdr_len = (d4_u32)d4_get_be16(pkt + 0) + (d4_u32)d4_get_be16(pkt + 11) + 2u;
    if ((size_t)hdr_len != pkt_len) return 0;
    expected_len = (size_t)pkt[53] * 62u + 58u;
    if (expected_len != pkt_len) return 0;
    if (is_host != 0u || in_session == 0u || substate != 0u) return 0;
    if (session_state != 2u && session_state != 139u) return 0;
    return d4_get_be64(pkt + 29) == current_sid_be ? 1 : 0;
}

d4_u32 d4_open_tag_stage_window(d4_u8 *stage_table, size_t count)
{
    /* Flips only 0 bytes at entry+1 (0x82C32AF9 + k*16) where stage id at entry+0 != 0xFF. */
    d4_u32 opened = 0u;
    size_t k;
    if (!stage_table || count > 32u) return 0u;
    for (k = 0u; k < count; k++) {
        d4_u8 *entry = stage_table + k * D4_TAG_STAGE_STRIDE;
        if (entry[0] == 0xFFu) continue;
        if (entry[1] != 0u) continue;
        entry[1] = 1u;
        opened |= (1u << k);
    }
    return opened;
}

void d4_close_tag_stage_window(d4_u8 *stage_table, size_t count, d4_u32 opened_mask)
{
    size_t k;
    if (!stage_table || count > 32u) return;
    for (k = 0u; k < count; k++) {
        d4_u8 *entry = stage_table + k * D4_TAG_STAGE_STRIDE;
        if (((opened_mask >> k) & 1u) != 0u && entry[1] == 1u) {
            entry[1] = 0u;
        }
    }
}

size_t d4_enc_room_search(d4_u8 max_rooms, d4_u8 *out, size_t cap)
{
    if (!out || cap < 1u || max_rooms < 1u || max_rooms > D4_MAX_SEARCH_ROOMS) return 0;
    out[0] = max_rooms;
    return 1u;
}

/* doa4mods: BOARD_READ and BOARD (server/internal/wire/tcp.go) */
size_t d4_enc_board_read(d4_u32 view, d4_u16 rating_prop, d4_u8 mode, d4_u32 start_rank,
                         d4_u64 xuid, d4_u8 rows, d4_u8 *out, size_t cap)
{
    if (!out || cap < 20u || rows < 1u || rows > D4_MAX_BOARD_ROWS) return 0;
    d4_put_le32(out, view);
    d4_put_le16(out + 4, rating_prop);
    out[6] = mode;
    d4_put_le32(out + 7, start_rank);
    d4_put_le64(out + 11, xuid);
    out[19] = rows;
    return 20u;
}

int d4_dec_board(const d4_u8 *b, size_t n, d4_u32 *req_out, D4BoardPage *out)
{
    D4Rd r;
    d4_u32 i, k;
    if (!b || !req_out || !out) return 0;
    memset(out, 0, sizeof *out);
    rd_init(&r, b, n);
    *req_out = rd_u32(&r);
    out->view = rd_u32(&r);
    out->rating_prop = rd_u16(&r);
    out->total = rd_u32(&r);
    out->rows = rd_u8(&r);
    if (!r.ok || out->rows > D4_MAX_BOARD_ROWS) return 0;
    for (i = 0; i < out->rows; i++) {
        D4BoardRow *row = &out->row[i];
        const d4_u8 *p;
        size_t len;
        row->rank = rd_u32(&r);
        row->xuid = rd_u64(&r);
        len = (size_t)rd_u8(&r);
        if (!r.ok || len > D4_MAX_NAME) return 0;
        p = rd_take(&r, len);
        for (k = 0; p && k < len; k++) row->name[k] = p[k] >= 0x20u && p[k] < 0x7Fu ? (char)p[k] : '?';
        row->props = rd_u8(&r);
        if (!r.ok || row->props > D4_MAX_BOARD_PROPS) return 0;
        for (k = 0; k < row->props; k++) {
            row->prop[k].id = rd_u16(&r);
            rd_u8(&r);                       /* op */
            row->prop[k].type = rd_u8(&r);
            row->prop[k].value = rd_u64(&r);
        }
        if (!r.ok) return 0;
    }
    return r.ok && r.off == r.n;
}

size_t d4_enc_sid_only(const d4_u8 sid[8], d4_u8 *out, size_t cap)
{
    if (!out || cap < 8u) return 0;
    memcpy(out, sid, 8);
    return 8u;
}

size_t d4_enc_room_heartbeat(const d4_u8 sid[8], d4_u8 filled,
                             const d4_u8 *qos, size_t qos_len,
                             d4_u8 *out, size_t cap)
{
    size_t pos = 0;
    if (!out || qos_len > D4_MAX_QOS || cap < 8u + 1u + 2u + qos_len) return 0;
    memcpy(out + pos, sid, 8); pos += 8;
    out[pos++] = filled;
    d4_put_le16(out + pos, (d4_u16)qos_len); pos += 2;
    if (qos && qos_len > 0) { memcpy(out + pos, qos, qos_len); pos += qos_len; }
    return pos;
}

size_t d4_enc_rtt_report(d4_u16 rtt_ms, d4_u8 *out, size_t cap)
{
    if (!out || cap < 2u) return 0;
    d4_put_le16(out, rtt_ms);
    return 2u;
}

size_t d4_enc_pong(d4_u32 req, d4_u8 *out, size_t cap)
{
    if (!out || cap < 4u) return 0;
    d4_put_le32(out, req);
    return 4u;
}

/* ---- TCP Body Decoders ---- */
int d4_dec_challenge(const d4_u8 *b, size_t n, D4Challenge *out)
{
    if (!b || !out || n != 32u + 16u + 64u) return 0;
    memcpy(out->server_eph, b, 32);
    memcpy(out->server_nonce, b + 32, 16);
    memcpy(out->sig, b + 48, 64);
    return 1;
}

int d4_dec_refuse(const d4_u8 *b, size_t n, D4Refuse *out)
{
    D4Rd r;
    size_t tlen;
    const d4_u8 *p;
    if (!b || !out) return 0;
    rd_init(&r, b, n);
    out->code = rd_u8(&r);
    tlen = (size_t)rd_u8(&r);
    if (!r.ok || tlen > D4_MAX_REFUSE_TEXT) return 0;
    p = rd_take(&r, tlen);
    if (!r.ok || r.off != r.n) return 0;
    if (tlen > 0) memcpy(out->text, p, tlen);
    out->text[tlen] = '\0';
    return 1;
}

int d4_dec_welcome(const d4_u8 *b, size_t n, D4Welcome *out)
{
    D4Rd r;
    const d4_u8 *tk;
    if (!b || !out) return 0;
    rd_init(&r, b, n);
    out->number = rd_u32(&r);
    out->xuid = rd_u64(&r);
    tk = rd_take(&r, 16);
    if (tk) memcpy(out->udp_ticket, tk, 16);
    out->udp_port = rd_u16(&r);
    out->heartbeat_s = rd_u8(&r);
    rd_skip_views(&r);
    rd_skip_boards(&r);
    return r.ok && r.off == r.n;
}

int d4_dec_ack(const d4_u8 *b, size_t n, d4_u32 *req_out, d4_u8 *status_out)
{
    if (!b || n != 5u) return 0;
    if (req_out) *req_out = d4_get_le32(b);
    if (status_out) *status_out = b[4];
    return 1;
}

int d4_dec_room_reply(const d4_u8 *b, size_t n, D4RoomReply *out)
{
    if (!b || !out || n != 21u) return 0;
    out->req = d4_get_le32(b);
    out->status = b[4];
    memcpy(out->token, b + 5, 16);
    return 1;
}

int d4_dec_members(const d4_u8 *b, size_t n, D4Members *out)
{
    D4Rd r;
    const d4_u8 *p;
    size_t cnt, i;
    if (!b || !out) return 0;
    rd_init(&r, b, n);
    p = rd_take(&r, 8); if (p) memcpy(out->sid, p, 8);
    p = rd_take(&r, 16); if (p) memcpy(out->token, p, 16);
    out->verdict = rd_u8(&r);
    cnt = (size_t)rd_u8(&r);
    if (!r.ok || cnt < 1u || cnt > D4_MAX_MEMBERS) return 0;
    out->count = cnt;
    for (i = 0; i < cnt && r.ok; i++) {
        D4Member *m = &out->members[i];
        size_t nl;
        m->number = rd_u32(&r);
        m->xuid = rd_u64(&r);
        nl = (size_t)rd_u8(&r);
        if (!r.ok || nl > D4_MAX_NAME) return 0;
        p = rd_take(&r, nl);
        if (p && nl > 0) memcpy(m->name, p, nl);
        m->name[nl] = '\0';
        m->flags = rd_u8(&r);
        p = rd_take(&r, 4); if (p) memcpy(m->ip, p, 4);
        m->port = rd_u16(&r);
    }
    return r.ok && r.off == r.n;
}

int d4_dec_room_gone(const d4_u8 *b, size_t n, d4_u8 sid_out[8], d4_u8 *reason_out)
{
    if (!b || n != 9u) return 0;
    if (sid_out) memcpy(sid_out, b, 8);
    if (reason_out) *reason_out = b[8];
    return 1;
}

int d4_dec_room_list(const d4_u8 *b, size_t n, d4_u32 *req_out,
                     D4RoomEntry *entries_out, size_t max_out, size_t *count_out)
{
    D4Rd r;
    d4_u32 req;
    size_t cnt, i, kept = 0;
    if (!b) return 0;
    rd_init(&r, b, n);
    req = rd_u32(&r);
    cnt = (size_t)rd_u8(&r);
    for (i = 0; i < cnt && r.ok; i++) {
        const d4_u8 *sid, *recp, *qosp;
        d4_u32 host_num;
        d4_u8 filled, total, verdict;
        d4_u16 rtt;
        size_t rlen, qlen;
        sid = rd_take(&r, 8);
        host_num = rd_u32(&r);
        filled = rd_u8(&r);
        total = rd_u8(&r);
        rtt = rd_u16(&r);
        verdict = rd_u8(&r);
        rlen = (size_t)rd_u16(&r);
        if (!r.ok || rlen > D4_MAX_RECORD) return 0;
        recp = rd_take(&r, rlen);
        qlen = (size_t)rd_u16(&r);
        if (!r.ok || qlen > D4_MAX_QOS) return 0;
        qosp = rd_take(&r, qlen);
        if (!r.ok) return 0;
        if (entries_out && kept < max_out) {
            D4RoomEntry *e = &entries_out[kept++];
            memcpy(e->sid, sid, 8);
            e->host_number = host_num;
            e->filled = filled;
            e->total = total;
            e->host_rtt_ms = rtt;
            e->verdict = verdict;
            if (rlen > 0) memcpy(e->record, recp, rlen);
            e->record_len = rlen;
            e->qos_len = qlen <= sizeof e->qos ? qlen : sizeof e->qos;
            if (e->qos_len > 0) memcpy(e->qos, qosp, e->qos_len);
        }
    }
    if (!r.ok || r.off != r.n) return 0;
    if (req_out) *req_out = req;
    if (count_out) *count_out = kept;
    return 1;
}

/* ---- UDP Datagram Codecs ---- */
static void put_udp_hdr(d4_u8 *out, d4_u8 kind)
{
    d4_put_le32(out, D4_MAGIC_UDP);
    out[4] = D4_UDP_VER;
    out[5] = kind;
}

static int check_udp_hdr(const d4_u8 *b, size_t n, d4_u8 kind)
{
    return n >= D4_UDP_HEADER && d4_get_le32(b) == D4_MAGIC_UDP && b[4] == D4_UDP_VER && b[5] == kind;
}

size_t d4_enc_udp_hello0(d4_u32 number, d4_u8 out[D4_HELLO_SIZE])
{
    memset(out, 0, D4_HELLO_SIZE);
    put_udp_hdr(out, D4_KIND_HELLO0);
    d4_put_le32(out + 6, number);
    return D4_HELLO_SIZE;
}

size_t d4_enc_udp_hello1(d4_u32 number, const d4_u8 cookie[16], d4_u32 counter,
                         const d4_u8 mac[16], d4_u8 out[D4_HELLO_SIZE])
{
    memset(out, 0, D4_HELLO_SIZE);
    put_udp_hdr(out, D4_KIND_HELLO1);
    d4_put_le32(out + 6, number);
    memcpy(out + 10, cookie, 16);
    d4_put_le32(out + 26, counter);
    memcpy(out + 30, mac, 16);
    return D4_HELLO_SIZE;
}

size_t d4_enc_udp_ping(d4_u32 number, d4_u32 t_ms, const d4_u8 mac[16], d4_u8 out[30])
{
    put_udp_hdr(out, D4_KIND_PING);
    d4_put_le32(out + 6, number);
    d4_put_le32(out + 10, t_ms);
    memcpy(out + 14, mac, 16);
    return 30u;
}

size_t d4_enc_udp_relay(const d4_u8 token[16], d4_u32 from, d4_u32 to, d4_u8 chan,
                        const d4_u8 *payload, size_t payload_len,
                        d4_u8 *out, size_t cap)
{
    if (!out || payload_len > D4_MAX_GAME_PAYLOAD || cap < D4_RELAY_HEADER + payload_len) return 0;
    put_udp_hdr(out, D4_KIND_RELAY);
    memcpy(out + 6, token, 16);
    d4_put_le32(out + 22, from);
    d4_put_le32(out + 26, to);
    out[30] = chan;
    if (payload && payload_len > 0) memcpy(out + 31, payload, payload_len);
    return D4_RELAY_HEADER + payload_len;
}

size_t d4_enc_udp_prepong(const d4_u8 probe_token[16], d4_u32 from, d4_u32 to,
                          d4_u32 id, d4_u32 t_ms, d4_u8 out[38])
{
    put_udp_hdr(out, D4_KIND_PRE_PONG);
    memcpy(out + 6, probe_token, 16);
    d4_put_le32(out + 22, from);
    d4_put_le32(out + 26, to);
    d4_put_le32(out + 30, id);
    d4_put_le32(out + 34, t_ms);
    return 38u;
}

int d4_dec_udp_cookie(const d4_u8 *b, size_t n, d4_u8 cookie_out[16])
{
    if (!check_udp_hdr(b, n, D4_KIND_COOKIE) || n != 22u) return 0;
    memcpy(cookie_out, b + 6, 16);
    return 1;
}

int d4_dec_udp_hello_ok(const d4_u8 *b, size_t n, d4_u32 *counter_out, d4_u8 ip_out[4], d4_u16 *port_out)
{
    if (!check_udp_hdr(b, n, D4_KIND_HELLO_OK) || n != 16u) return 0;
    if (counter_out) *counter_out = d4_get_le32(b + 6);
    if (ip_out) memcpy(ip_out, b + 10, 4);
    if (port_out) *port_out = d4_get_le16(b + 14);
    return 1;
}

int d4_dec_udp_pong(const d4_u8 *b, size_t n, d4_u32 *t_ms_out)
{
    if (!check_udp_hdr(b, n, D4_KIND_PONG) || n != 10u) return 0;
    if (t_ms_out) *t_ms_out = d4_get_le32(b + 6);
    return 1;
}

int d4_dec_udp_relay(const d4_u8 *b, size_t n, d4_u8 token_out[16],
                     d4_u32 *from_out, d4_u32 *to_out, d4_u8 *chan_out,
                     const d4_u8 **payload_out, size_t *payload_len_out)
{
    size_t plen;
    if (!check_udp_hdr(b, n, D4_KIND_RELAY) || n < D4_RELAY_HEADER) return 0;
    plen = n - D4_RELAY_HEADER;
    if (plen > D4_MAX_GAME_PAYLOAD) return 0;
    if (token_out) memcpy(token_out, b + 6, 16);
    if (from_out) *from_out = d4_get_le32(b + 22);
    if (to_out) *to_out = d4_get_le32(b + 26);
    if (chan_out) *chan_out = b[30];
    if (payload_out) *payload_out = b + D4_RELAY_HEADER;
    if (payload_len_out) *payload_len_out = plen;
    return 1;
}

int d4_dec_udp_preprobe(const d4_u8 *b, size_t n, d4_u8 probe_token_out[16],
                        d4_u32 *from_out, d4_u32 *to_out, d4_u32 *id_out, d4_u32 *t_ms_out)
{
    if (!check_udp_hdr(b, n, D4_KIND_PRE_PROBE) || n != 44u) return 0;
    if (probe_token_out) memcpy(probe_token_out, b + 6, 16);
    if (from_out) *from_out = d4_get_le32(b + 22);
    if (to_out) *to_out = d4_get_le32(b + 26);
    if (id_out) *id_out = d4_get_le32(b + 30);
    if (t_ms_out) *t_ms_out = d4_get_le32(b + 34);
    return 1;
}
