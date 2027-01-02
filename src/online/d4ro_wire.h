/* DOA4 Crossplay Step 2 - D4RO / D4RM wire codec & address helpers (plain C89).
 * Endian-neutral: produces and consumes identical little-endian wire bytes on both
 * Xbox 360 (big-endian PPC32) and x86-64 hosts.
 */
#ifndef D4RO_WIRE_H
#define D4RO_WIRE_H

#include "d4ro_types.h"

#define D4_PROTO_VER           3u
#define D4_MAGIC_TCP           0x4F523444u /* "D4RO" LE */
#define D4_MAGIC_UDP           0x4D523444u /* "D4RM" LE */
#define D4_UDP_VER             1u
#define D4_DIR_CLIENT          0x43u       /* 'C' */
#define D4_DIR_SERVER          0x53u       /* 'S' */

#define D4_MAX_FRAME           65535u
#define D4_FRAME_OVERHEAD      21u         /* 1 type + 4 seq + 16 mac */
#define D4_MAX_FRAME_BODY      (D4_MAX_FRAME - D4_FRAME_OVERHEAD)

#define D4_MAX_BUILD_ID        32u
#define D4_MAX_REFUSE_TEXT     120u
#define D4_MAX_NAME            15u
#define D4_MAX_RECORD          8192u
#define D4_MAX_QOS             4096u
#define D4_MAX_MEMBERS         16u
#define D4_MAX_SEARCH_ROOMS    25u
#define D4_MAX_RECORD_PAIRS    64u
#define D4_MAX_GAME_PAYLOAD    1210u
#define D4_UDP_HEADER          6u
#define D4_HELLO_SIZE          64u
#define D4_RELAY_HEADER        31u         /* 6 udp hdr + 16 token + 4 from + 4 to + 1 chan */
#define D4_PROBE_PAYLOAD       8u

/* TCP message types */
#define D4_TYPE_HELLO          1u
#define D4_TYPE_CHALLENGE      2u
#define D4_TYPE_REFUSE         3u
#define D4_TYPE_SIGNIN         4u
#define D4_TYPE_WELCOME        5u
#define D4_TYPE_ACK            9u
#define D4_TYPE_ROOM_CREATE    10u
#define D4_TYPE_ROOM_CREATED   11u
#define D4_TYPE_ROOM_SEARCH    12u
#define D4_TYPE_ROOM_LIST      13u
#define D4_TYPE_ROOM_JOIN      14u
#define D4_TYPE_ROOM_JOINED    15u
#define D4_TYPE_ROOM_LEAVE     16u
#define D4_TYPE_ROOM_DELETE    17u
#define D4_TYPE_ROOM_START     18u
#define D4_TYPE_ROOM_END       19u
#define D4_TYPE_ROOM_HEARTBEAT 20u
#define D4_TYPE_ROOM_CLAIM     22u
#define D4_TYPE_BOARD_READ     33u  /* doa4mods: the rankings */
#define D4_TYPE_BOARD          34u
#define D4_TYPE_RTT_REPORT     40u
#define D4_TYPE_PING           41u
#define D4_TYPE_PONG           42u
#define D4_TYPE_MEMBERS        50u
#define D4_TYPE_ROOM_GONE      51u
#define D4_TYPE_REPLACED       52u
#define D4_TYPE_MATCH_START    70u
#define D4_TYPE_MATCH_RESULT   71u
#define D4_TYPE_MATCH_SETTLED  72u

/* Room / ACK status codes (server/internal/rooms/rooms.go) */
#define D4_STATUS_DONE         0u
#define D4_STATUS_REFUSED      2u
#define D4_STATUS_NO_ROOM      3u
#define D4_STATUS_RETRY_ACK    7u

/* Match attestation outcomes & bounds (server/internal/wire/tcp.go) */
#define D4_MAX_TEAM_PLAYERS               2u
#define D4_MATCH_OUTCOME_TEAM_A_WIN       1u
#define D4_MATCH_OUTCOME_TEAM_B_WIN       2u
#define D4_MATCH_OUTCOME_DRAW             3u
#define D4_MATCH_OUTCOME_FORFEIT_BY_OTHER 4u
#define D4_MATCH_OUTCOME_FORFEIT_BY_SELF  5u

/* Retail Tag stage list table geometry (0x82C32AF8, 17 entries x 16 bytes) */
#define D4_TAG_STAGE_COUNT     17u
#define D4_TAG_STAGE_STRIDE    16u

/* Member flags */
#define D4_MEMBER_FLAG_HOST    0x01u
#define D4_MEMBER_FLAG_CONSOLE 0x08u

/* UDP datagram kinds */
#define D4_KIND_HELLO0         1u
#define D4_KIND_COOKIE         2u
#define D4_KIND_HELLO1         3u
#define D4_KIND_HELLO_OK       4u
#define D4_KIND_PING           5u
#define D4_KIND_PONG           6u
#define D4_KIND_RELAY          7u
#define D4_KIND_DIRECT         8u
#define D4_KIND_PRE_PROBE      9u
#define D4_KIND_PRE_PONG       10u

/* Relay / Direct channels */
#define D4_CHAN_GAME           0u
#define D4_CHAN_PROBE          1u
#define D4_CHAN_PONG           2u

/* Player number <-> XUID / fake 10.x.x.x address / 36-byte XNADDR (WIRE.md W3) */
#define D4_XUID_BASE           ((d4_u64)0x0009000000000000ull)
#define D4_GAME_NET            0x0A000000u
#define D4_GAME_PORT           1000u
#define D4_MAX_NUMBER          0x00FFFFFFu

int    d4_valid_number(d4_u32 n);
d4_u64 d4_xuid_of(d4_u32 n);
int    d4_number_of_xuid(d4_u64 xuid, d4_u32 *out);
d4_u32 d4_game_addr_of(d4_u32 n); /* host-value 0x0Axxxxxx; write with d4_put_be32 for in_addr */
int    d4_number_of_game_addr(d4_u32 addr, d4_u32 *out);
void   d4_xnaddr_of(d4_u32 n, d4_u8 out36[36]);
int    d4_number_of_xnaddr(const d4_u8 xnaddr[36], d4_u32 *out);

/* Key-value Record (sorted by ASCII key, matching rp::meet::Record / wire.Record) */
typedef struct {
    char   key[33];
    char   val[128];
} D4RecordPair;

typedef struct {
    D4RecordPair pairs[D4_MAX_RECORD_PAIRS];
    size_t       count;
} D4Record;

void        d4_record_clear(D4Record *r);
int         d4_record_set(D4Record *r, const char *key, const char *val);
const char *d4_record_get(const D4Record *r, const char *key);
/* Returns encoded byte length, or 0 on overflow/error. */
size_t      d4_record_encode(const D4Record *r, d4_u8 *out, size_t cap);
/* Returns 1 on success, 0 on malformed blob. */
int         d4_record_decode(const d4_u8 *buf, size_t len, D4Record *out);

/* ---- Decoded TCP structs ---- */
typedef struct {
    d4_u8 server_eph[32];
    d4_u8 server_nonce[16];
    d4_u8 sig[64];
} D4Challenge;

typedef struct {
    d4_u8 code;
    char  text[D4_MAX_REFUSE_TEXT + 1];
} D4Refuse;

typedef struct {
    d4_u32 number;
    d4_u64 xuid;
    d4_u8  udp_ticket[16];
    d4_u16 udp_port;
    d4_u8  heartbeat_s;
} D4Welcome;

typedef struct {
    d4_u32 req;
    d4_u8  status;
    d4_u8  token[16];
} D4RoomReply; /* ROOM_CREATED and ROOM_JOINED have identical wire layout */

typedef struct {
    d4_u32 number;
    d4_u64 xuid;
    char   name[D4_MAX_NAME + 1];
    d4_u8  flags;
    d4_u8  ip[4];
    d4_u16 port;
} D4Member;

typedef struct {
    d4_u8    sid[8];
    d4_u8    token[16];
    d4_u8    verdict;
    size_t   count;
    D4Member members[D4_MAX_MEMBERS];
} D4Members;

typedef struct {
    d4_u8  sid[8];
    d4_u32 host_number;
    d4_u8  filled;
    d4_u8  total;
    d4_u16 host_rtt_ms;
    d4_u8  verdict;
    d4_u8  record[D4_MAX_RECORD];
    size_t record_len;
    d4_u8  qos[512]; /* DOA4 QoS data is 304 bytes; excess truncated safely if >512 */
    size_t qos_len;
} D4RoomEntry;

/* doa4mods: one page of a ranking (BOARD): at most 10 players with their values */
#define D4_MAX_BOARD_ROWS  10u
#define D4_MAX_BOARD_PROPS 64u
#define D4_BOARD_FROM_RANK 0u
#define D4_BOARD_AROUND    1u
typedef struct {
    d4_u32 rank;
    d4_u64 xuid;
    char   name[D4_MAX_NAME + 1];
    d4_u32 props;
    struct { d4_u16 id; d4_u8 type; d4_u64 value; } prop[D4_MAX_BOARD_PROPS];
} D4BoardRow;
typedef struct {
    d4_u32     view, total, rows;
    d4_u16     rating_prop;
    D4BoardRow row[D4_MAX_BOARD_ROWS];
} D4BoardPage;

/* ---- TCP Framing ---- */
/* Returns total framed length (4 + D4_FRAME_OVERHEAD + body_len), or 0 on error. */
size_t d4_frame_pack(const d4_u8 *key32, d4_u8 dir, d4_u8 type, d4_u32 seq,
                     const d4_u8 *body, size_t body_len, d4_u8 *out, size_t out_cap);

/* Unframes a complete frame buffer (4 + len bytes).
 * Returns 1 if valid (and sets *type_out, *seq_out, *body_out, *body_len_out), 0 on error. */
int    d4_frame_unpack(const d4_u8 *key32, d4_u8 dir, d4_u32 want_seq,
                       const d4_u8 *frame, size_t frame_len,
                       d4_u8 *type_out, d4_u32 *seq_out,
                       const d4_u8 **body_out, size_t *body_len_out);

/* ---- TCP Body Encoders (return body length or 0 on error) ---- */
size_t d4_enc_hello(const char *build_id, const d4_u8 client_eph[32], const d4_u8 client_nonce[16],
                    d4_u8 *out, size_t cap);
size_t d4_enc_signin(const d4_u8 pubkey[32], const char *name, const d4_u8 sig[64],
                     d4_u8 *out, size_t cap);
size_t d4_enc_room_create(const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                          const d4_u8 *record, size_t record_len,
                          const d4_u8 *qos, size_t qos_len,
                          d4_u8 *out, size_t cap);
size_t d4_enc_room_claim(const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                         const d4_u8 *record, size_t record_len,
                         const d4_u8 *qos, size_t qos_len,
                         d4_u8 *out, size_t cap);
size_t d4_enc_match_start(const d4_u8 sid[8], d4_u32 match_seq,
                          d4_u8 track, d4_u8 mode, d4_u8 rounds,
                          const d4_u64 *team_a, size_t team_a_count,
                          const d4_u64 *team_b, size_t team_b_count,
                          d4_u8 *out, size_t cap);
size_t d4_enc_match_result(const d4_u8 sid[8], d4_u32 match_seq, d4_u8 outcome,
                           d4_u8 *out, size_t cap);
d4_u8  d4_build_match_outcome(d4_u8 local_team, int local_won, int draw,
                              int forfeit_by_other, int forfeit_by_self);
int    d4_should_update_migrated_host_addr(const d4_u8 *pkt, size_t pkt_len,
                                           d4_u32 from_in_addr, d4_u64 current_sid_be,
                                           d4_u32 is_host, d4_u32 in_session,
                                           d4_u32 substate, d4_u32 session_state);
d4_u32 d4_open_tag_stage_window(d4_u8 *stage_table, size_t count);
void   d4_close_tag_stage_window(d4_u8 *stage_table, size_t count, d4_u32 opened_mask);
size_t d4_enc_room_search(d4_u8 max_rooms, d4_u8 *out, size_t cap);
size_t d4_enc_sid_only(const d4_u8 sid[8], d4_u8 *out, size_t cap);
size_t d4_enc_room_heartbeat(const d4_u8 sid[8], d4_u8 filled,
                             const d4_u8 *qos, size_t qos_len,
                             d4_u8 *out, size_t cap);
size_t d4_enc_board_read(d4_u32 view, d4_u16 rating_prop, d4_u8 mode, d4_u32 start_rank,
                         d4_u64 xuid, d4_u8 rows, d4_u8 *out, size_t cap);
size_t d4_enc_rtt_report(d4_u16 rtt_ms, d4_u8 *out, size_t cap);
size_t d4_enc_pong(d4_u32 req, d4_u8 *out, size_t cap);

/* ---- TCP Body Decoders (return 1 on success, 0 on malformed) ---- */
int d4_dec_challenge(const d4_u8 *b, size_t n, D4Challenge *out);
int d4_dec_refuse(const d4_u8 *b, size_t n, D4Refuse *out);
int d4_dec_welcome(const d4_u8 *b, size_t n, D4Welcome *out);
int d4_dec_ack(const d4_u8 *b, size_t n, d4_u32 *req_out, d4_u8 *status_out);
int d4_dec_room_reply(const d4_u8 *b, size_t n, D4RoomReply *out);
int d4_dec_members(const d4_u8 *b, size_t n, D4Members *out);
int d4_dec_room_gone(const d4_u8 *b, size_t n, d4_u8 sid_out[8], d4_u8 *reason_out);
/* Decodes ROOM_LIST into caller-supplied array of up to max_out entries. */
int d4_dec_room_list(const d4_u8 *b, size_t n, d4_u32 *req_out,
                     D4RoomEntry *entries_out, size_t max_out, size_t *count_out);

int d4_dec_board(const d4_u8 *b, size_t n, d4_u32 *req_out, D4BoardPage *out);

/* ---- UDP Datagram Encoders / Decoders ---- */
size_t d4_enc_udp_hello0(d4_u32 number, d4_u8 out[D4_HELLO_SIZE]);
size_t d4_enc_udp_hello1(d4_u32 number, const d4_u8 cookie[16], d4_u32 counter,
                         const d4_u8 mac[16], d4_u8 out[D4_HELLO_SIZE]);
size_t d4_enc_udp_ping(d4_u32 number, d4_u32 t_ms, const d4_u8 mac[16], d4_u8 out[30]);
size_t d4_enc_udp_relay(const d4_u8 token[16], d4_u32 from, d4_u32 to, d4_u8 chan,
                        const d4_u8 *payload, size_t payload_len,
                        d4_u8 *out, size_t cap);
size_t d4_enc_udp_prepong(const d4_u8 probe_token[16], d4_u32 from, d4_u32 to,
                          d4_u32 id, d4_u32 t_ms, d4_u8 out[38]);

int d4_dec_udp_cookie(const d4_u8 *b, size_t n, d4_u8 cookie_out[16]);
int d4_dec_udp_hello_ok(const d4_u8 *b, size_t n, d4_u32 *counter_out, d4_u8 ip_out[4], d4_u16 *port_out);
int d4_dec_udp_pong(const d4_u8 *b, size_t n, d4_u32 *t_ms_out);
int d4_dec_udp_relay(const d4_u8 *b, size_t n, d4_u8 token_out[16],
                     d4_u32 *from_out, d4_u32 *to_out, d4_u8 *chan_out,
                     const d4_u8 **payload_out, size_t *payload_len_out);
int d4_dec_udp_preprobe(const d4_u8 *b, size_t n, d4_u8 probe_token_out[16],
                        d4_u32 *from_out, d4_u32 *to_out, d4_u32 *id_out, d4_u32 *t_ms_out);

#endif /* D4RO_WIRE_H */
