/* DOA4 Crossplay Step 2 - Portable C89 D4RO/D4RM protocol state machine.
 * Zero heap allocation, endian-neutral, OS-agnostic (abstracted via D4ProtoConfig callbacks).
 * Runs identically on Xbox 360 (VS2010 XDK, big-endian PPC32) and x86-64 host tests.
 */
#ifndef D4RO_PROTO_H
#define D4RO_PROTO_H

#include "d4ro_types.h"
#include "d4ro_wire.h"
#include "d4ro_match_guard.h"

#define D4_PROTO_RX_CAP        65544u  /* 4 + 65535 + slack */
#define D4_PROTO_TX_CAP        32768u
#define D4_PROTO_GAME_RING     64u     /* inbound game datagram ring */
#define D4_PROTO_MAX_HELD      16u     /* held RELAY datagrams before MEMBERS arrives */
#define D4_PROTO_HOLD_MS       2000u
#define D4_PROTO_RTT_WIN          9u
#define D4_PROTO_INPUT_HIST       64u     /* dedup table for 0xFFB1 bundle repeats */
#define D4_CLAIM_RETRY_MS         350u
#define D4_CLAIM_RETRY_WINDOW_MS  2500u
#define D4_TCP_KEEPALIVE_IDLE_MS  20000u

typedef enum {
    D4_CLAIM_NONE = 0,
    D4_CLAIM_CLAIMING = 1,
    D4_CLAIM_WAIT_RETRY = 2,
    D4_CLAIM_FALLBACK = 3
} D4ClaimStage;

typedef enum {
    D4_TCP_DISCONNECTED = 0,
    D4_TCP_WAIT_CHALLENGE = 1,
    D4_TCP_WAIT_WELCOME = 2,
    D4_TCP_READY = 3,
    D4_TCP_REFUSED = 4,
    D4_TCP_ERROR = 5
} D4TcpState;

typedef enum {
    D4_UDP_IDLE = 0,
    D4_UDP_NEED_HELLO0 = 1,
    D4_UDP_WAIT_OK = 2,
    D4_UDP_OK = 3
} D4UdpState;

typedef struct {
    char  build_id[D4_MAX_BUILD_ID + 1];
    char  name[D4_MAX_NAME + 1];
    d4_u8 player_seed[32];
    d4_u8 server_pub[32];

    /* Platform I/O callbacks */
    int    (*tcp_send)(void *ctx, const d4_u8 *buf, size_t len);
    int    (*udp_send)(void *ctx, const d4_u8 *buf, size_t len);
    d4_u32 (*now_ms)(void *ctx);
    int    (*rand_bytes)(void *ctx, d4_u8 *buf, size_t len);
    void   (*log_fn)(void *ctx, const char *line);
    void   (*on_desync)(void *ctx, d4_u32 tick, d4_u64 ours, d4_u64 theirs);
    void  *ctx;
} D4ProtoConfig;

typedef struct {
    d4_u32 from;
    d4_u16 len;
    d4_u8  data[D4_MAX_GAME_PAYLOAD];
} D4GamePkt;

typedef struct {
    int    used;
    d4_u32 from;
    d4_u8  chan;
    d4_u32 at_ms;
    d4_u16 len;
    d4_u8  data[D4_MAX_GAME_PAYLOAD];
} D4HeldPkt;

typedef struct {
    d4_u32 samples[D4_PROTO_RTT_WIN];
    size_t count;
    size_t head;
} D4RttWin;

typedef struct {
    d4_u32   number;
    D4RttWin rtt;
    d4_u32   last_probe_ms;
} D4PeerRtt;

typedef struct {
    int    used;
    d4_u64 match_id;
    d4_u64 sender;
    d4_u32 frame;
} D4SeenInput;

typedef struct {
    int   pending;
    int   done;
    d4_u32 seq;
    d4_u8 status;
    d4_u8 sid[8];
    d4_u8 token[16];
} D4PendingRoomOp;

typedef struct {
    int         pending;
    int         done;
    d4_u32      seq;
    size_t      count;
    D4RoomEntry entries[D4_MAX_SEARCH_ROOMS];
} D4PendingSearch;

/* doa4mods: ranking pages asked for */
#define D4_MAX_BOARD_READS 4u
#define D4_BOARD_FREE    0
#define D4_BOARD_WAITING 1
#define D4_BOARD_READY   2
#define D4_BOARD_FAILED  3
typedef struct {
    int         state;
    d4_u32      seq;
    D4BoardPage page;
} D4PendingBoard;

typedef struct {
    int          active;
    D4ClaimStage stage;
    d4_u8        orig_sid[8];
    d4_u8        fallback_sid[8];
    d4_u8        pub_slots;
    d4_u8        priv_slots;
    d4_u8        record[D4_MAX_RECORD];
    size_t       record_len;
    d4_u8        qos[512];
    size_t       qos_len;
    d4_u32       started_ms;
    d4_u32       retry_at_ms;
    d4_u32       last_attempt_members_gen;
    int          fell_back;
} D4ClaimState;

typedef struct {
    d4_u32 hello0_sent;
    d4_u32 hello1_sent;
    d4_u32 cookies_rx;
    d4_u32 hello_ok_rx;
    d4_u32 udp_pings_sent;
    d4_u32 udp_pongs_rx;
    d4_u32 relays_tx;
    d4_u32 relays_rx;
    d4_u32 probe_pongs_tx;
    d4_u32 pre_pongs_tx;
    d4_u32 bundles_rx;
    d4_u32 bundles_bad;
    d4_u32 pc_ctrl_dropped;
    d4_u32 desync_rx;
    d4_u32 desync_matched;
    d4_u32 desync_confirmed;
    d4_u32 rx_ring_drops;
    d4_u32 tcp_pings_sent;
    d4_u32 claim_retries;
    d4_u32 claim_fallbacks;
    d4_u32 match_settled_rx;
} D4ProtoCounters;

typedef struct {
    D4ProtoConfig cfg;

    /* TCP state */
    D4TcpState tcp_state;
    d4_u8      refuse_code;
    char       refuse_text[D4_MAX_REFUSE_TEXT + 1];
    char       last_err[96];

    int        has_session_key;
    d4_u8      session_key[32];
    d4_u8      client_eph_sec[32];
    d4_u8      hello_body[128];
    size_t     hello_len;

    d4_u32     tx_seq;
    d4_u32     rx_seq;
    d4_u32     last_tcp_tx_ms;
    d4_u8      tcp_rx[D4_PROTO_RX_CAP];
    size_t     tcp_rx_len;
    d4_u8      tcp_tx[D4_PROTO_TX_CAP];
    size_t     tcp_tx_len;

    /* Identity assigned by WELCOME */
    d4_u32     self_number;
    d4_u64     self_xuid;
    d4_u8      udp_ticket[16];
    d4_u16     udp_port;
    d4_u8      heartbeat_s;

    /* Pending TCP requests */
    D4PendingRoomOp req_create;
    D4PendingRoomOp req_join;
    D4PendingSearch req_search;
    D4PendingBoard  req_board[D4_MAX_BOARD_READS];
    D4ClaimState    claim;
    int             cancelled_create_pending;
    d4_u32          cancelled_create_seq;
    d4_u8           cancelled_create_sid[8];

    /* Room state */
    int        has_room;
    int        hosting;
    d4_u8      room_sid[8];
    d4_u8      room_token[16];
    D4Members  members;
    d4_u32     members_gen;
    d4_u8      hosted_qos[512];
    size_t     hosted_qos_len;
    d4_u32     last_hb_ms;

    /* UDP carrier state (relay-only) */
    D4UdpState udp_state;
    d4_u8      udp_cookie[16];
    int        has_cookie;
    d4_u32     udp_counter;
    d4_u32     udp_epoch_first;
    d4_u32     udp_epoch_last;
    d4_u32     udp_last_hello_ms;
    d4_u32     udp_last_cookie_hello_ms;
    int        udp_cookie_deferred;
    d4_u32     udp_last_ping_ms;
    d4_u32     udp_last_rtt_report_ms;
    d4_u32     udp_probe_seq;
    D4RttWin   server_rtt;
    D4PeerRtt  peer_rtts[D4_MAX_MEMBERS];

    /* Held datagrams before MEMBERS arrives */
    D4HeldPkt  held[D4_PROTO_MAX_HELD];

    /* Inbound game datagram ring (plain DOA4 packets, bundles already unpacked) */
    D4GamePkt  rx_ring[D4_PROTO_GAME_RING];
    size_t     rx_head;
    size_t     rx_tail;
    size_t     rx_count;

    /* Bundle repeat dedup ring */
    D4SeenInput seen_inputs[D4_PROTO_INPUT_HIST];
    size_t      seen_next;

    /* Live 0xFFB4 desync detector */
    D4DesyncWatch desync_watch;

    D4ProtoCounters counters;
} D4Proto;

/* Initialize state machine with config (copies cfg). */
void d4_proto_init(D4Proto *p, const D4ProtoConfig *cfg);

/* Called when TCP socket finishes connecting; queues HELLO immediately. */
int  d4_proto_on_tcp_connected(D4Proto *p);

/* Called when TCP socket drops/closes. Preserves room UDP state if desired, clears TCP state. */
void d4_proto_on_tcp_disconnected(D4Proto *p, const char *reason);

/* Feed raw TCP bytes received from server. Returns 1 on OK, 0 on fatal protocol error. */
int  d4_proto_on_tcp_bytes(D4Proto *p, const d4_u8 *data, size_t len);

/* Feed one raw UDP datagram received from server. */
void d4_proto_on_udp_datagram(D4Proto *p, const d4_u8 *data, size_t len);

/* Periodic tick (call every ~4-16 ms): flushes TCP tx, drives UDP hello/ping/probes/heartbeats. */
void d4_proto_tick(D4Proto *p);

/* ---- High-level room actions (require D4_TCP_READY) ---- */
int  d4_proto_room_create(D4Proto *p, const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                          const d4_u8 *record, size_t record_len,
                          const d4_u8 *qos, size_t qos_len);
int  d4_proto_room_claim(D4Proto *p, const d4_u8 orig_sid[8], const d4_u8 fallback_sid[8],
                         d4_u8 pub_slots, d4_u8 priv_slots,
                         const d4_u8 *record, size_t record_len,
                         const d4_u8 *qos, size_t qos_len);
void d4_proto_cancel_create(D4Proto *p);
int  d4_proto_room_search(D4Proto *p, d4_u8 max_rooms);
/* Asks for a ranking page; returns its place in req_board, or -1.  The caller sets the state back to D4_BOARD_FREE. */
int  d4_proto_board_read(D4Proto *p, d4_u32 view, d4_u16 rating_prop, d4_u8 mode, d4_u32 start_rank,
                         d4_u64 xuid, d4_u8 rows);
int  d4_proto_room_join(D4Proto *p, const d4_u8 sid[8]);
int  d4_proto_room_leave(D4Proto *p, const d4_u8 sid[8]);
int  d4_proto_room_delete(D4Proto *p, const d4_u8 sid[8]);
int  d4_proto_room_start(D4Proto *p, const d4_u8 sid[8]);
int  d4_proto_room_end(D4Proto *p, const d4_u8 sid[8]);
void d4_proto_set_hosted_qos(D4Proto *p, const d4_u8 *qos, size_t qos_len);
int  d4_proto_match_start(D4Proto *p, const d4_u8 sid[8], d4_u32 match_seq,
                          d4_u8 track, d4_u8 mode, d4_u8 rounds,
                          const d4_u64 *team_a, size_t team_a_count,
                          const d4_u64 *team_b, size_t team_b_count);
int  d4_proto_match_result(D4Proto *p, const d4_u8 sid[8], d4_u32 match_seq, d4_u8 outcome);

/* ---- Game datagram send/recv (UDP relay) ---- */
int  d4_proto_send_game(D4Proto *p, d4_u32 to_number, const d4_u8 *payload, size_t len);
int  d4_proto_recv_game(D4Proto *p, d4_u32 *from_out, d4_u8 *buf, size_t cap, size_t *len_out);

/* Record local fight hash tick and broadcast 0xFFB4 to all remote room members. */
void d4_proto_note_and_send_desync(D4Proto *p, const D4DesyncCheck *chk);

/* ---- Queries ---- */
int    d4_proto_is_member(const D4Proto *p, d4_u32 number);
int    d4_proto_peer_ping_ms(const D4Proto *p, d4_u32 number, d4_u32 *ms_out);
int    d4_proto_server_rtt_ms(const D4Proto *p, d4_u32 *ms_out);

#endif /* D4RO_PROTO_H */
