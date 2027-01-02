/* DOA4 Crossplay Step 2 - Portable C89 D4RO/D4RM protocol state machine. */
#include "d4ro_proto.h"
#include "d4ro_crypto.h"
#include <stdio.h>

static void proto_log(D4Proto *p, const char *msg)
{
    if (p && p->cfg.log_fn && msg) {
        p->cfg.log_fn(p->cfg.ctx, msg);
    }
}

static d4_u32 proto_now(D4Proto *p)
{
    return (p && p->cfg.now_ms) ? p->cfg.now_ms(p->cfg.ctx) : 0u;
}

static d4_u32 rtt_median(const D4RttWin *w)
{
    d4_u32 tmp[D4_PROTO_RTT_WIN];
    size_t i, j, n = w->count;
    if (n == 0) return 0u;
    if (n > D4_PROTO_RTT_WIN) n = D4_PROTO_RTT_WIN;
    for (i = 0; i < n; i++) tmp[i] = w->samples[i];
    for (i = 1; i < n; i++) {
        d4_u32 v = tmp[i];
        j = i;
        while (j > 0 && tmp[j - 1] > v) {
            tmp[j] = tmp[j - 1];
            j--;
        }
        tmp[j] = v;
    }
    return tmp[n / 2u];
}

static void rtt_push(D4RttWin *w, d4_u32 ms)
{
    if (ms > 60000u) return;
    w->samples[w->head] = ms;
    w->head = (w->head + 1u) % D4_PROTO_RTT_WIN;
    if (w->count < D4_PROTO_RTT_WIN) w->count++;
}

static D4PeerRtt *find_or_alloc_peer_rtt(D4Proto *p, d4_u32 num)
{
    size_t i, empty = D4_MAX_MEMBERS;
    for (i = 0; i < D4_MAX_MEMBERS; i++) {
        if (p->peer_rtts[i].number == num) return &p->peer_rtts[i];
        if (p->peer_rtts[i].number == 0u && empty == D4_MAX_MEMBERS) empty = i;
    }
    if (empty < D4_MAX_MEMBERS) {
        memset(&p->peer_rtts[empty], 0, sizeof p->peer_rtts[empty]);
        p->peer_rtts[empty].number = num;
        return &p->peer_rtts[empty];
    }
    return NULL;
}

static int seen_input_has(const D4Proto *p, const D4InputInfo *info)
{
    size_t i;
    for (i = 0; i < D4_PROTO_INPUT_HIST; i++) {
        const D4SeenInput *s = &p->seen_inputs[i];
        if (s->used && s->match_id == info->match_id &&
            s->sender == info->sender && s->frame == info->frame) {
            return 1;
        }
    }
    return 0;
}

static void seen_input_note(D4Proto *p, const D4InputInfo *info)
{
    D4SeenInput *s = &p->seen_inputs[p->seen_next];
    s->used = 1;
    s->match_id = info->match_id;
    s->sender = info->sender;
    s->frame = info->frame;
    p->seen_next = (p->seen_next + 1u) % D4_PROTO_INPUT_HIST;
}

static int rx_ring_push(D4Proto *p, d4_u32 from, const d4_u8 *data, size_t len)
{
    D4GamePkt *slot;
    if (len == 0u || len > D4_MAX_GAME_PAYLOAD) return 0;
    if (p->rx_count >= D4_PROTO_GAME_RING) {
        p->counters.rx_ring_drops++;
        return 0;
    }
    slot = &p->rx_ring[p->rx_tail];
    slot->from = from;
    slot->len = (d4_u16)len;
    memcpy(slot->data, data, len);
    p->rx_tail = (p->rx_tail + 1u) % D4_PROTO_GAME_RING;
    p->rx_count++;
    return 1;
}

static void deliver_chan0_payload(D4Proto *p, d4_u32 from, const d4_u8 *payload, size_t len)
{
    if (len == 0u || len > D4_MAX_GAME_PAYLOAD) return;

    /* Drop PC-only 0xFFB2 (ready) and 0xFFB3 (rollback cap) signals. */
    if (d4_is_pc_control_packet(payload, len)) {
        p->counters.pc_ctrl_dropped++;
        return;
    }

    /* Handle 0xFFB4 live fight-state desync digest. */
    if (d4_is_desync_packet(payload, len)) {
        D4DesyncCheck chk;
        p->counters.desync_rx++;
        if (d4_desync_parse(payload, len, &chk)) {
            d4_u64 ours = 0;
            int matched = 0;
            int confirmed = d4_desync_watch_note_theirs(&p->desync_watch, &chk, &ours, &matched);
            if (matched) p->counters.desync_matched++;
            if (confirmed) {
                p->counters.desync_confirmed++;
                if (p->cfg.on_desync) {
                    p->cfg.on_desync(p->cfg.ctx, chk.tick, ours, chk.state);
                }
            }
        }
        return;
    }

    /* Handle 0xFFB1 input bundles: unpack repeats oldest-first, then primary. */
    if (len >= 2u && d4_get_be16(payload) == D4_MAGIC_BUNDLE) {
        D4UnpackedBundle bun;
        size_t i;
        if (!d4_unpack_bundle(payload, len, &bun)) {
            p->counters.bundles_bad++;
            return;
        }
        p->counters.bundles_rx++;
        /* Repeats are pieces[1..count-1] oldest-first; keep >= 2 free slots for primary. */
        for (i = 1u; i < bun.count; i++) {
            D4InputInfo info;
            if (D4_PROTO_GAME_RING - p->rx_count < 2u) break;
            if (d4_parse_input(bun.pieces[i].ptr, bun.pieces[i].len, &info)) {
                if (!seen_input_has(p, &info)) {
                    if (rx_ring_push(p, from, bun.pieces[i].ptr, bun.pieces[i].len)) {
                        seen_input_note(p, &info);
                    }
                }
            }
        }
        /* Primary piece[0] always enters if room in ring. */
        if (rx_ring_push(p, from, bun.pieces[0].ptr, bun.pieces[0].len)) {
            D4InputInfo info;
            if (d4_parse_input(bun.pieces[0].ptr, bun.pieces[0].len, &info)) {
                seen_input_note(p, &info);
            }
        }
        return;
    }

    /* Plain game datagram */
    if (rx_ring_push(p, from, payload, len)) {
        D4InputInfo info;
        if (d4_parse_input(payload, len, &info)) {
            seen_input_note(p, &info);
        }
    }
}

static void tcp_flush(D4Proto *p)
{
    int sent;
    if (!p->cfg.tcp_send || p->tcp_tx_len == 0u) return;
    sent = p->cfg.tcp_send(p->cfg.ctx, p->tcp_tx, p->tcp_tx_len);
    if (sent > 0) {
        size_t n = (size_t)sent;
        if (n >= p->tcp_tx_len) {
            p->tcp_tx_len = 0u;
        } else {
            memmove(p->tcp_tx, p->tcp_tx + n, p->tcp_tx_len - n);
            p->tcp_tx_len -= n;
        }
    }
}

static d4_u32 tcp_queue_frame(D4Proto *p, d4_u8 type, const d4_u8 *body, size_t body_len)
{
    d4_u32 seq;
    size_t need = 4u + D4_FRAME_OVERHEAD + body_len;
    size_t written;
    if (need > D4_PROTO_TX_CAP - p->tcp_tx_len) {
        tcp_flush(p);
        if (need > D4_PROTO_TX_CAP - p->tcp_tx_len) return 0u;
    }
    seq = p->tx_seq;
    written = d4_frame_pack(p->has_session_key ? p->session_key : NULL,
                            D4_DIR_CLIENT, type, seq, body, body_len,
                            p->tcp_tx + p->tcp_tx_len, D4_PROTO_TX_CAP - p->tcp_tx_len);
    if (written == 0u) return 0u;
    p->tx_seq++;
    p->tcp_tx_len += written;
    p->last_tcp_tx_ms = proto_now(p);
    tcp_flush(p);
    return seq;
}

static void udp_send_raw(D4Proto *p, const d4_u8 *buf, size_t len)
{
    if (p->cfg.udp_send && buf && len > 0u) {
        p->cfg.udp_send(p->cfg.ctx, buf, len);
    }
}

static void udp_send_hello0(D4Proto *p, d4_u32 now)
{
    d4_u8 pkt[D4_HELLO_SIZE];
    if (!d4_valid_number(p->self_number)) return;
    d4_enc_udp_hello0(p->self_number, pkt);
    udp_send_raw(p, pkt, sizeof pkt);
    p->udp_last_hello_ms = now;
    p->counters.hello0_sent++;
}

static void udp_send_hello1(D4Proto *p, d4_u32 now, int from_cookie)
{
    d4_u8 mac[16];
    d4_u8 pkt[D4_HELLO_SIZE];
    if (!d4_valid_number(p->self_number) || !p->has_cookie) return;
    p->udp_counter++;
    if (p->udp_epoch_first == 0u) p->udp_epoch_first = p->udp_counter;
    p->udp_epoch_last = p->udp_counter;
    d4_hello1_mac(p->udp_ticket, p->self_number, p->udp_cookie, p->udp_counter, mac);
    d4_enc_udp_hello1(p->self_number, p->udp_cookie, p->udp_counter, mac, pkt);
    udp_send_raw(p, pkt, sizeof pkt);
    p->udp_last_hello_ms = now;
    if (from_cookie) {
        p->udp_last_cookie_hello_ms = now;
        p->udp_cookie_deferred = 0;
    }
    p->counters.hello1_sent++;
}

static void clear_room_state(D4Proto *p)
{
    p->has_room = 0;
    p->hosting = 0;
    memset(p->room_sid, 0, 8);
    memset(p->room_token, 0, 16);
    memset(&p->members, 0, sizeof p->members);
    memset(p->peer_rtts, 0, sizeof p->peer_rtts);
    memset(p->held, 0, sizeof p->held);
    memset(p->seen_inputs, 0, sizeof p->seen_inputs);
    p->seen_next = 0u;
    d4_desync_watch_reset(&p->desync_watch);
}

static int members_has_host(const D4Members *m)
{
    size_t i;
    if (!m) return 0;
    for (i = 0u; i < m->count; i++) {
        if ((m->members[i].flags & D4_MEMBER_FLAG_HOST) != 0u) return 1;
    }
    return 0;
}

static int claim_resubmit(D4Proto *p)
{
    d4_u8 body[32 + D4_MAX_RECORD + 512];
    size_t blen;
    d4_u32 seq;
    if (p->tcp_state != D4_TCP_READY) return 0;
    blen = d4_enc_room_claim(p->claim.orig_sid, p->claim.pub_slots, p->claim.priv_slots,
                             p->claim.record, p->claim.record_len,
                             p->claim.qos, p->claim.qos_len, body, sizeof body);
    if (blen == 0u) return 0;
    seq = tcp_queue_frame(p, D4_TYPE_ROOM_CLAIM, body, blen);
    if (seq == 0u) return 0;

    p->req_create.pending = 1;
    p->req_create.done = 0;
    p->req_create.seq = seq;
    memcpy(p->req_create.sid, p->claim.orig_sid, 8u);
    p->claim.stage = D4_CLAIM_CLAIMING;
    p->claim.last_attempt_members_gen = p->members_gen;
    p->counters.claim_retries++;
    return 1;
}

static void claim_transition_to_fallback(D4Proto *p, int post_leave)
{
    d4_u8 body[32 + D4_MAX_RECORD + 512];
    size_t blen;
    d4_u32 seq;

    if (p->has_room && !p->hosting && memcmp(p->room_sid, p->claim.orig_sid, 8u) == 0) {
        if (post_leave && p->tcp_state == D4_TCP_READY) {
            d4_u8 lbody[8];
            d4_enc_sid_only(p->claim.orig_sid, lbody, sizeof lbody);
            tcp_queue_frame(p, D4_TYPE_ROOM_LEAVE, lbody, 8u);
        }
        clear_room_state(p);
    }

    p->claim.stage = D4_CLAIM_FALLBACK;
    p->claim.fell_back = 1;
    p->counters.claim_fallbacks++;

    blen = d4_enc_room_create(p->claim.fallback_sid, p->claim.pub_slots, p->claim.priv_slots,
                              p->claim.record, p->claim.record_len,
                              p->claim.qos, p->claim.qos_len, body, sizeof body);
    seq = (blen > 0u && p->tcp_state == D4_TCP_READY)
              ? tcp_queue_frame(p, D4_TYPE_ROOM_CREATE, body, blen)
              : 0u;
    if (seq == 0u) {
        p->claim.active = 0;
        p->claim.stage = D4_CLAIM_NONE;
        p->req_create.pending = 0;
        p->req_create.done = 1;
        p->req_create.status = 0xFFu;
        return;
    }

    p->req_create.pending = 1;
    p->req_create.done = 0;
    p->req_create.seq = seq;
    memcpy(p->req_create.sid, p->claim.fallback_sid, 8u);
    proto_log(p, "rooms: claim refused, falling back to ROOM_CREATE");
}

static void claim_handle_failure(D4Proto *p, d4_u32 now, int retryable, int post_leave)
{
    int still_member = p->has_room && !p->hosting &&
                       memcmp(p->room_sid, p->claim.orig_sid, 8u) == 0;
    int in_window = (d4_u32)(now - p->claim.started_ms) < D4_CLAIM_RETRY_WINDOW_MS;

    if (retryable && in_window && still_member) {
        int fresh_hostless = (p->members_gen != p->claim.last_attempt_members_gen &&
                              !members_has_host(&p->members));
        if (fresh_hostless && claim_resubmit(p)) {
            return;
        }
        p->req_create.seq = 0u;
        p->claim.stage = D4_CLAIM_WAIT_RETRY;
        p->claim.retry_at_ms = now + D4_CLAIM_RETRY_MS;
        return;
    }
    claim_transition_to_fallback(p, post_leave);
}

static void release_held_for_members(D4Proto *p, d4_u32 now)
{
    size_t i;
    for (i = 0; i < D4_PROTO_MAX_HELD; i++) {
        D4HeldPkt *h = &p->held[i];
        if (!h->used) continue;
        if ((d4_u32)(now - h->at_ms) >= D4_PROTO_HOLD_MS) {
            h->used = 0;
            continue;
        }
        if (d4_proto_is_member(p, h->from)) {
            if (h->chan == D4_CHAN_GAME) {
                deliver_chan0_payload(p, h->from, h->data, h->len);
            } else if (h->chan == D4_CHAN_PROBE && h->len == D4_PROBE_PAYLOAD) {
                d4_u8 out[D4_RELAY_HEADER + D4_PROBE_PAYLOAD];
                size_t n = d4_enc_udp_relay(p->room_token, p->self_number, h->from,
                                            D4_CHAN_PONG, h->data, D4_PROBE_PAYLOAD, out, sizeof out);
                if (n > 0u) {
                    udp_send_raw(p, out, n);
                    p->counters.probe_pongs_tx++;
                }
            }
            h->used = 0;
        }
    }
}

void d4_proto_init(D4Proto *p, const D4ProtoConfig *cfg)
{
    memset(p, 0, sizeof *p);
    if (cfg) p->cfg = *cfg;
    p->tcp_state = D4_TCP_DISCONNECTED;
    p->udp_state = D4_UDP_IDLE;
    p->heartbeat_s = 15u;
    d4_desync_watch_reset(&p->desync_watch);
}

int d4_proto_on_tcp_connected(D4Proto *p)
{
    d4_u8 eph_pub[32];
    d4_u8 nonce[16];
    if (!p || !p->cfg.rand_bytes) return 0;

    p->tcp_rx_len = 0u;
    p->tcp_tx_len = 0u;
    p->tx_seq = 1u;
    p->rx_seq = 1u;
    p->last_tcp_tx_ms = proto_now(p);
    p->has_session_key = 0;
    memset(p->session_key, 0, sizeof p->session_key);
    p->refuse_code = 0u;
    p->refuse_text[0] = '\0';
    p->last_err[0] = '\0';
    p->cancelled_create_pending = 0;
    p->cancelled_create_seq = 0u;

    if (!p->cfg.rand_bytes(p->cfg.ctx, p->client_eph_sec, 32u)) return 0;
    if (!p->cfg.rand_bytes(p->cfg.ctx, nonce, 16u)) return 0;
    d4_x25519_public(p->client_eph_sec, eph_pub);

    p->hello_len = d4_enc_hello(p->cfg.build_id, eph_pub, nonce, p->hello_body, sizeof p->hello_body);
    if (p->hello_len == 0u) return 0;

    if (tcp_queue_frame(p, D4_TYPE_HELLO, p->hello_body, p->hello_len) == 0u) return 0;
    p->tcp_state = D4_TCP_WAIT_CHALLENGE;
    return 1;
}

void d4_proto_on_tcp_disconnected(D4Proto *p, const char *reason)
{
    if (!p) return;
    p->tcp_state = D4_TCP_DISCONNECTED;
    p->has_session_key = 0;
    p->tcp_rx_len = 0u;
    p->tcp_tx_len = 0u;
    if (reason) {
        size_t n = strlen(reason);
        if (n >= sizeof p->last_err) n = sizeof p->last_err - 1u;
        memcpy(p->last_err, reason, n);
        p->last_err[n] = '\0';
    }
    if (p->req_create.pending) { p->req_create.pending = 0; p->req_create.done = 1; p->req_create.status = 0xFFu; }
    p->claim.active = 0;
    p->claim.stage = D4_CLAIM_NONE;
    p->cancelled_create_pending = 0;
    p->cancelled_create_seq = 0u;
    if (p->req_join.pending)   { p->req_join.pending = 0;   p->req_join.done = 1;   p->req_join.status = 0xFFu; }
    if (p->req_search.pending) { p->req_search.pending = 0; p->req_search.done = 1; p->req_search.count = 0u; }
    {
        size_t i;
        for (i = 0; i < D4_MAX_BOARD_READS; i++)
            if (p->req_board[i].state == D4_BOARD_WAITING) p->req_board[i].state = D4_BOARD_FAILED;
    }
}

static int handle_tcp_frame(D4Proto *p, d4_u8 type, d4_u32 seq, const d4_u8 *body, size_t blen)
{
    d4_u32 now = proto_now(p);

    if (p->tcp_state == D4_TCP_WAIT_CHALLENGE) {
        if (type == D4_TYPE_REFUSE) {
            D4Refuse ref;
            if (d4_dec_refuse(body, blen, &ref)) {
                p->refuse_code = ref.code;
                memcpy(p->refuse_text, ref.text, sizeof ref.text);
            }
            p->tcp_state = D4_TCP_REFUSED;
            proto_log(p, "tcp refused during challenge");
            return 0;
        }
        if (type == D4_TYPE_CHALLENGE) {
            D4Challenge ch;
            d4_u8 transcript[64];
            d4_u8 pub[32];
            d4_u8 sig[64];
            d4_u8 sbody[192];
            size_t slen;
            if (!d4_dec_challenge(body, blen, &ch)) {
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            if (!d4_verify_challenge(p->cfg.server_pub, p->hello_body, p->hello_len,
                                     ch.server_eph, ch.server_nonce, ch.sig)) {
                proto_log(p, "server challenge signature invalid");
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            if (!d4_derive_session_key(p->client_eph_sec, ch.server_eph,
                                       p->hello_body, p->hello_len,
                                       body, blen, p->session_key, transcript)) {
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            p->has_session_key = 1;
            d4_ed25519_public(p->cfg.player_seed, pub);
            d4_sign_signin(p->cfg.player_seed, transcript, sig);
            slen = d4_enc_signin(pub, p->cfg.name, sig, sbody, sizeof sbody);
            if (slen == 0u || tcp_queue_frame(p, D4_TYPE_SIGNIN, sbody, slen) == 0u) {
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            p->tcp_state = D4_TCP_WAIT_WELCOME;
            return 1;
        }
        p->tcp_state = D4_TCP_ERROR;
        return 0;
    }

    if (p->tcp_state == D4_TCP_WAIT_WELCOME) {
        if (type == D4_TYPE_REFUSE) {
            D4Refuse ref;
            if (d4_dec_refuse(body, blen, &ref)) {
                p->refuse_code = ref.code;
                memcpy(p->refuse_text, ref.text, sizeof ref.text);
            }
            p->tcp_state = D4_TCP_REFUSED;
            proto_log(p, "tcp refused during signin");
            return 0;
        }
        if (type == D4_TYPE_WELCOME) {
            D4Welcome w;
            if (!d4_dec_welcome(body, blen, &w)) {
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            p->self_number = w.number;
            p->self_xuid = w.xuid;
            memcpy(p->udp_ticket, w.udp_ticket, 16);
            p->udp_port = w.udp_port;
            p->heartbeat_s = w.heartbeat_s ? w.heartbeat_s : 15u;
            p->tcp_state = D4_TCP_READY;

            /* Begin UDP registration */
            p->udp_state = D4_UDP_NEED_HELLO0;
            p->has_cookie = 0;
            p->udp_counter = 0u;
            p->udp_epoch_first = 0u;
            p->udp_epoch_last = 0u;
            p->udp_cookie_deferred = 0;
            udp_send_hello0(p, now);
            return 1;
        }
        p->tcp_state = D4_TCP_ERROR;
        return 0;
    }

    /* Authenticated READY state */
    switch (type) {
    case D4_TYPE_PING: {
        d4_u8 pb[4];
        d4_enc_pong(seq, pb, sizeof pb);
        tcp_queue_frame(p, D4_TYPE_PONG, pb, sizeof pb);
        return 1;
    }
    case D4_TYPE_PONG:
        return 1;
    case D4_TYPE_ACK: {
        d4_u32 req = 0u;
        d4_u8 status = 0u;
        if (d4_dec_ack(body, blen, &req, &status)) {
            size_t i;
            for (i = 0; i < D4_MAX_BOARD_READS; i++) /* an ACK instead of a BOARD: refused */
                if (p->req_board[i].state == D4_BOARD_WAITING && p->req_board[i].seq == req) p->req_board[i].state = D4_BOARD_FAILED;
            if (p->cancelled_create_pending && req == p->cancelled_create_seq) {
                p->cancelled_create_pending = 0;
                p->cancelled_create_seq = 0u;
                return 1;
            }
            if (p->claim.active && p->claim.stage == D4_CLAIM_CLAIMING &&
                p->req_create.pending && req == p->req_create.seq) {
                claim_handle_failure(p, now, status == D4_STATUS_RETRY_ACK, 1);
            }
        }
        return 1;
    }
    case D4_TYPE_ROOM_CREATED: {
        D4RoomReply rep;
        if (d4_dec_room_reply(body, blen, &rep)) {
            if (p->cancelled_create_pending && rep.req == p->cancelled_create_seq) {
                d4_u8 csid[8];
                memcpy(csid, p->cancelled_create_sid, 8u);
                p->cancelled_create_pending = 0;
                p->cancelled_create_seq = 0u;
                if (rep.status == D4_STATUS_DONE) {
                    d4_proto_room_delete(p, csid);
                }
                return 1;
            }
            if (p->req_create.pending && rep.req == p->req_create.seq) {
                if (p->claim.active && p->claim.stage == D4_CLAIM_CLAIMING) {
                    if (rep.status == D4_STATUS_DONE) {
                        p->claim.active = 0;
                        p->claim.stage = D4_CLAIM_NONE;
                        p->req_create.pending = 0;
                        p->req_create.done = 1;
                        p->req_create.status = 0u;
                        memcpy(p->req_create.sid, p->claim.orig_sid, 8u);
                        memcpy(p->req_create.token, rep.token, 16u);
                        p->has_room = 1;
                        p->hosting = 1;
                        memcpy(p->room_sid, p->claim.orig_sid, 8u);
                        memcpy(p->room_token, rep.token, 16u);
                        p->last_hb_ms = now;
                    } else {
                        claim_handle_failure(p, now, rep.status == D4_STATUS_REFUSED,
                                             rep.status != D4_STATUS_NO_ROOM);
                    }
                } else {
                    if (p->claim.active && p->claim.stage == D4_CLAIM_FALLBACK) {
                        p->claim.active = 0;
                        p->claim.stage = D4_CLAIM_NONE;
                        memcpy(p->req_create.sid, p->claim.fallback_sid, 8u);
                    }
                    p->req_create.pending = 0;
                    p->req_create.done = 1;
                    p->req_create.status = rep.status;
                    memcpy(p->req_create.token, rep.token, 16);
                    if (rep.status == 0u) {
                        p->has_room = 1;
                        p->hosting = 1;
                        memcpy(p->room_sid, p->req_create.sid, 8);
                        memcpy(p->room_token, rep.token, 16);
                        p->last_hb_ms = now;
                    }
                }
            }
        }
        return 1;
    }
    case D4_TYPE_ROOM_JOINED: {
        D4RoomReply rep;
        if (d4_dec_room_reply(body, blen, &rep) && p->req_join.pending && rep.req == p->req_join.seq) {
            p->req_join.pending = 0;
            p->req_join.done = 1;
            p->req_join.status = rep.status;
            memcpy(p->req_join.token, rep.token, 16);
            if (rep.status == 0u) {
                p->has_room = 1;
                p->hosting = 0;
                memcpy(p->room_sid, p->req_join.sid, 8);
                memcpy(p->room_token, rep.token, 16);
            }
        }
        return 1;
    }
    case D4_TYPE_BOARD: {
        static D4BoardPage page;             /* only under the protocol's lock */
        d4_u32 req;
        size_t i;
        int ok;
        if (blen < 4u) return 1;
        ok = d4_dec_board(body, blen, &req, &page);
        req = d4_get_le32(body);
        for (i = 0; i < D4_MAX_BOARD_READS; i++) {
            if (p->req_board[i].state != D4_BOARD_WAITING || p->req_board[i].seq != req) continue;
            if (ok) p->req_board[i].page = page;
            p->req_board[i].state = ok ? D4_BOARD_READY : D4_BOARD_FAILED;
        }
        return 1;
    }
    case D4_TYPE_ROOM_LIST: {
        d4_u32 req = 0;
        size_t cnt = 0;
        if (d4_dec_room_list(body, blen, &req, p->req_search.entries, D4_MAX_SEARCH_ROOMS, &cnt)) {
            if (p->req_search.pending && req == p->req_search.seq) {
                p->req_search.pending = 0;
                p->req_search.done = 1;
                p->req_search.count = cnt;
            }
        }
        return 1;
    }
    case D4_TYPE_MEMBERS: {
        D4Members m;
        if (d4_dec_members(body, blen, &m)) {
            int same_token;
            if (p->claim.active && p->claim.stage == D4_CLAIM_FALLBACK &&
                memcmp(m.sid, p->claim.orig_sid, 8u) == 0) {
                return 1;
            }
            same_token = p->has_room && memcmp(p->room_token, m.token, 16) == 0;
            if (!same_token) {
                memset(p->held, 0, sizeof p->held);
                memset(p->peer_rtts, 0, sizeof p->peer_rtts);
                memset(p->seen_inputs, 0, sizeof p->seen_inputs);
                p->seen_next = 0u;
                d4_desync_watch_reset(&p->desync_watch);
            }
            p->has_room = 1;
            memcpy(p->room_sid, m.sid, 8);
            memcpy(p->room_token, m.token, 16);
            p->members = m;
            p->members_gen++;
            release_held_for_members(p, now);

            if (p->claim.active && p->claim.stage == D4_CLAIM_WAIT_RETRY &&
                memcmp(m.sid, p->claim.orig_sid, 8u) == 0 && !members_has_host(&m)) {
                if ((d4_u32)(now - p->claim.started_ms) < D4_CLAIM_RETRY_WINDOW_MS) {
                    claim_resubmit(p);
                }
            }
        }
        return 1;
    }
    case D4_TYPE_ROOM_GONE: {
        d4_u8 sid[8];
        d4_u8 reason = 0;
        if (d4_dec_room_gone(body, blen, sid, &reason)) {
            if (p->has_room && memcmp(p->room_sid, sid, 8) == 0) {
                clear_room_state(p);
            }
            if (p->claim.active && p->claim.stage == D4_CLAIM_WAIT_RETRY &&
                memcmp(p->claim.orig_sid, sid, 8u) == 0) {
                claim_transition_to_fallback(p, 0);
            }
        }
        return 1;
    }
    case D4_TYPE_MATCH_SETTLED:
        p->counters.match_settled_rx++;
        return 1;
    case D4_TYPE_REPLACED:
        proto_log(p, "session replaced by another connection");
        p->tcp_state = D4_TCP_ERROR;
        return 0;
    default:
        /* Safely ignore server pushes not needed by console Step 2 (e.g. PROMOS, ECONOMY_STATE). */
        return 1;
    }
}

int d4_proto_on_tcp_bytes(D4Proto *p, const d4_u8 *data, size_t len)
{
    size_t off = 0u;
    if (!p || !data) return 0;

    while (off < len) {
        size_t space = D4_PROTO_RX_CAP - p->tcp_rx_len;
        size_t take = len - off;
        if (take > space) take = space;
        if (take == 0u) {
            p->tcp_state = D4_TCP_ERROR;
            return 0;
        }
        memcpy(p->tcp_rx + p->tcp_rx_len, data + off, take);
        p->tcp_rx_len += take;
        off += take;

        while (p->tcp_rx_len >= 4u) {
            d4_u32 flen = d4_get_le32(p->tcp_rx);
            size_t total;
            d4_u8 type = 0;
            d4_u32 seq = 0;
            const d4_u8 *body = NULL;
            size_t blen = 0;

            if (flen < D4_FRAME_OVERHEAD || flen > D4_MAX_FRAME) {
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            total = 4u + (size_t)flen;
            if (p->tcp_rx_len < total) break;

            if (!d4_frame_unpack(p->has_session_key ? p->session_key : NULL,
                                 D4_DIR_SERVER, p->rx_seq,
                                 p->tcp_rx, total, &type, &seq, &body, &blen)) {
                proto_log(p, "tcp frame MAC or seq verification failed");
                p->tcp_state = D4_TCP_ERROR;
                return 0;
            }
            p->rx_seq++;
            if (!handle_tcp_frame(p, type, seq, body, blen)) {
                return 0;
            }
            if (p->tcp_rx_len > total) {
                memmove(p->tcp_rx, p->tcp_rx + total, p->tcp_rx_len - total);
            }
            p->tcp_rx_len -= total;
        }
    }
    return 1;
}

void d4_proto_on_udp_datagram(D4Proto *p, const d4_u8 *data, size_t len)
{
    d4_u32 now;
    d4_u8 kind;
    if (!p || !data || len < D4_UDP_HEADER) return;
    if (d4_get_le32(data) != D4_MAGIC_UDP || data[4] != D4_UDP_VER) return;
    kind = data[5];
    now = proto_now(p);

    switch (kind) {
    case D4_KIND_COOKIE: {
        d4_u8 ck[16];
        if (!d4_dec_udp_cookie(data, len, ck)) return;
        p->counters.cookies_rx++;
        memcpy(p->udp_cookie, ck, 16);
        p->has_cookie = 1;
        p->udp_epoch_first = 0u;
        p->udp_epoch_last = 0u;
        if (p->udp_state == D4_UDP_NEED_HELLO0) p->udp_state = D4_UDP_WAIT_OK;
        if (p->udp_last_cookie_hello_ms == 0u || (d4_u32)(now - p->udp_last_cookie_hello_ms) >= 1000u) {
            udp_send_hello1(p, now, 1);
        } else {
            p->udp_cookie_deferred = 1;
        }
        return;
    }
    case D4_KIND_HELLO_OK: {
        d4_u32 ctr = 0;
        d4_u8 ip[4];
        d4_u16 port = 0;
        if (!d4_dec_udp_hello_ok(data, len, &ctr, ip, &port)) return;
        if (p->udp_epoch_first != 0u && ctr >= p->udp_epoch_first && ctr <= p->udp_epoch_last) {
            p->counters.hello_ok_rx++;
            p->udp_state = D4_UDP_OK;
            p->udp_last_hello_ms = now;
        }
        return;
    }
    case D4_KIND_PONG: {
        d4_u32 t_ms = 0;
        if (!d4_dec_udp_pong(data, len, &t_ms)) return;
        p->counters.udp_pongs_rx++;
        rtt_push(&p->server_rtt, (d4_u32)(now - t_ms));
        return;
    }
    case D4_KIND_PRE_PROBE: {
        d4_u8 ptok[16];
        d4_u32 from = 0, to = 0, id = 0, t_ms = 0;
        d4_u8 out[38];
        if (!d4_dec_udp_preprobe(data, len, ptok, &from, &to, &id, &t_ms)) return;
        if (to != p->self_number || from == p->self_number || !d4_valid_number(from)) return;
        d4_enc_udp_prepong(ptok, p->self_number, from, id, t_ms, out);
        udp_send_raw(p, out, sizeof out);
        p->counters.pre_pongs_tx++;
        return;
    }
    case D4_KIND_RELAY: {
        d4_u8 tok[16];
        d4_u32 from = 0, to = 0;
        d4_u8 chan = 0;
        const d4_u8 *payload = NULL;
        size_t plen = 0;
        if (!d4_dec_udp_relay(data, len, tok, &from, &to, &chan, &payload, &plen)) return;
        if (!p->has_room || memcmp(tok, p->room_token, 16) != 0) return;
        if (to != p->self_number || from == p->self_number || !d4_valid_number(from)) return;
        if (chan == D4_CHAN_GAME && (plen < 1u || plen > D4_MAX_GAME_PAYLOAD)) return;
        if ((chan == D4_CHAN_PROBE || chan == D4_CHAN_PONG) && plen != D4_PROBE_PAYLOAD) return;
        if (chan > D4_CHAN_PONG) return;

        if (!d4_proto_is_member(p, from)) {
            /* Hold briefly until MEMBERS arrives */
            size_t i;
            for (i = 0; i < D4_PROTO_MAX_HELD; i++) {
                if (!p->held[i].used) {
                    p->held[i].used = 1;
                    p->held[i].from = from;
                    p->held[i].chan = chan;
                    p->held[i].at_ms = now;
                    p->held[i].len = (d4_u16)plen;
                    memcpy(p->held[i].data, payload, plen);
                    break;
                }
            }
            return;
        }

        p->counters.relays_rx++;
        if (chan == D4_CHAN_PROBE) {
            d4_u8 out[D4_RELAY_HEADER + D4_PROBE_PAYLOAD];
            size_t n = d4_enc_udp_relay(p->room_token, p->self_number, from,
                                        D4_CHAN_PONG, payload, D4_PROBE_PAYLOAD, out, sizeof out);
            if (n > 0u) {
                udp_send_raw(p, out, n);
                p->counters.probe_pongs_tx++;
            }
        } else if (chan == D4_CHAN_PONG) {
            d4_u32 sent_ms = d4_get_le32(payload + 4);
            D4PeerRtt *pr = find_or_alloc_peer_rtt(p, from);
            if (pr) rtt_push(&pr->rtt, (d4_u32)(now - sent_ms));
        } else {
            deliver_chan0_payload(p, from, payload, plen);
        }
        return;
    }
    default:
        return;
    }
}

void d4_proto_tick(D4Proto *p)
{
    d4_u32 now;
    if (!p) return;
    now = proto_now(p);
    tcp_flush(p);

    /* Expire old held packets */
    {
        size_t i;
        for (i = 0; i < D4_PROTO_MAX_HELD; i++) {
            if (p->held[i].used && (d4_u32)(now - p->held[i].at_ms) >= D4_PROTO_HOLD_MS) {
                p->held[i].used = 0;
            }
        }
    }

    /* UDP hello / keepalive */
    if (p->udp_state == D4_UDP_NEED_HELLO0) {
        if ((d4_u32)(now - p->udp_last_hello_ms) >= 1000u) {
            udp_send_hello0(p, now);
        }
    } else if (p->udp_state == D4_UDP_WAIT_OK) {
        if (p->udp_cookie_deferred && (d4_u32)(now - p->udp_last_cookie_hello_ms) >= 1000u) {
            udp_send_hello1(p, now, 1);
        } else if ((d4_u32)(now - p->udp_last_hello_ms) >= 1000u) {
            udp_send_hello1(p, now, 0);
        }
    } else if (p->udp_state == D4_UDP_OK) {
        if (p->udp_cookie_deferred && (d4_u32)(now - p->udp_last_cookie_hello_ms) >= 1000u) {
            udp_send_hello1(p, now, 1);
        } else if ((d4_u32)(now - p->udp_last_hello_ms) >= 10000u) {
            udp_send_hello1(p, now, 0);
        }
        /* Periodic UDP_PING (every 1 s) */
        if (p->udp_last_ping_ms == 0u || (d4_u32)(now - p->udp_last_ping_ms) >= 1000u) {
            d4_u8 mac[16], pkt[30];
            d4_udp_ping_mac(p->udp_ticket, p->self_number, now, mac);
            d4_enc_udp_ping(p->self_number, now, mac, pkt);
            udp_send_raw(p, pkt, sizeof pkt);
            p->udp_last_ping_ms = now;
            p->counters.udp_pings_sent++;
        }
        /* Periodic TCP RTT_REPORT (every 10 s once server RTT is known) */
        if (p->tcp_state == D4_TCP_READY && p->server_rtt.count > 0u) {
            if (p->udp_last_rtt_report_ms == 0u || (d4_u32)(now - p->udp_last_rtt_report_ms) >= 10000u) {
                d4_u32 med = rtt_median(&p->server_rtt);
                d4_u8 body[2];
                if (med > 65535u) med = 65535u;
                d4_enc_rtt_report((d4_u16)med, body, sizeof body);
                tcp_queue_frame(p, D4_TYPE_RTT_REPORT, body, sizeof body);
                p->udp_last_rtt_report_ms = now;
            }
        }
    }

    /* Periodic chan-1 relay probe to each remote member (every 250 ms) */
    if (p->has_room && p->udp_state == D4_UDP_OK) {
        size_t i;
        for (i = 0; i < p->members.count; i++) {
            d4_u32 num = p->members.members[i].number;
            D4PeerRtt *pr;
            if (num == p->self_number) continue;
            pr = find_or_alloc_peer_rtt(p, num);
            if (pr && (pr->last_probe_ms == 0u || (d4_u32)(now - pr->last_probe_ms) >= 250u)) {
                d4_u8 pl[8];
                d4_u8 out[D4_RELAY_HEADER + 8];
                size_t n;
                p->udp_probe_seq++;
                d4_put_le32(pl + 0, p->udp_probe_seq);
                d4_put_le32(pl + 4, now);
                n = d4_enc_udp_relay(p->room_token, p->self_number, num, D4_CHAN_PROBE,
                                     pl, sizeof pl, out, sizeof out);
                if (n > 0u) udp_send_raw(p, out, n);
                pr->last_probe_ms = now;
            }
        }
    }

    /* Periodic ROOM_HEARTBEAT while hosting */
    if (p->tcp_state == D4_TCP_READY && p->has_room && p->hosting) {
        d4_u32 iv = (d4_u32)p->heartbeat_s * 1000u;
        if (iv < 5000u) iv = 5000u;
        if ((d4_u32)(now - p->last_hb_ms) >= iv) {
            d4_u8 body[16 + 512];
            size_t blen = d4_enc_room_heartbeat(p->room_sid,
                                                (d4_u8)(p->members.count > 0 ? p->members.count : 1u),
                                                p->hosted_qos, p->hosted_qos_len,
                                                body, sizeof body);
            if (blen > 0u) tcp_queue_frame(p, D4_TYPE_ROOM_HEARTBEAT, body, blen);
            p->last_hb_ms = now;
        }
    }

    /* Advance pending ROOM_CLAIM retry / fallback window */
    if (p->claim.active && p->claim.stage == D4_CLAIM_WAIT_RETRY) {
        int still_member = p->has_room && !p->hosting &&
                           memcmp(p->room_sid, p->claim.orig_sid, 8u) == 0;
        if (!still_member) {
            claim_transition_to_fallback(p, 0);
        } else if ((d4_u32)(now - p->claim.started_ms) >= D4_CLAIM_RETRY_WINDOW_MS) {
            claim_transition_to_fallback(p, 1);
        } else if ((d4_s32)(now - p->claim.retry_at_ms) >= 0 ||
                   (p->members_gen != p->claim.last_attempt_members_gen && !members_has_host(&p->members))) {
            if (!claim_resubmit(p)) {
                p->claim.retry_at_ms = now + D4_CLAIM_RETRY_MS;
            }
        }
    }

    /* TCP idle keepalive: emit D4_TYPE_PING if idle >= 20 s without sending any TCP frame */
    if (p->tcp_state == D4_TCP_READY && (d4_u32)(now - p->last_tcp_tx_ms) >= D4_TCP_KEEPALIVE_IDLE_MS) {
        if (tcp_queue_frame(p, D4_TYPE_PING, NULL, 0u) != 0u) {
            p->counters.tcp_pings_sent++;
        }
    }
}

int d4_proto_room_create(D4Proto *p, const d4_u8 sid[8], d4_u8 pub_slots, d4_u8 priv_slots,
                         const d4_u8 *record, size_t record_len,
                         const d4_u8 *qos, size_t qos_len)
{
    d4_u8 body[32 + D4_MAX_RECORD + 512];
    size_t blen;
    d4_u32 seq;
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    if (qos_len > sizeof p->hosted_qos) qos_len = sizeof p->hosted_qos;
    blen = d4_enc_room_create(sid, pub_slots, priv_slots, record, record_len, qos, qos_len, body, sizeof body);
    if (blen == 0u) return 0;
    seq = tcp_queue_frame(p, D4_TYPE_ROOM_CREATE, body, blen);
    if (seq == 0u) return 0;

    memset(&p->claim, 0, sizeof p->claim);
    memset(&p->req_create, 0, sizeof p->req_create);
    p->req_create.pending = 1;
    p->req_create.seq = seq;
    memcpy(p->req_create.sid, sid, 8);
    p->hosted_qos_len = qos_len;
    if (qos && qos_len > 0u) memcpy(p->hosted_qos, qos, qos_len);
    return 1;
}

int d4_proto_room_claim(D4Proto *p, const d4_u8 orig_sid[8], const d4_u8 fallback_sid[8],
                        d4_u8 pub_slots, d4_u8 priv_slots,
                        const d4_u8 *record, size_t record_len,
                        const d4_u8 *qos, size_t qos_len)
{
    d4_u8 body[32 + D4_MAX_RECORD + 512];
    size_t blen;
    d4_u32 seq, now;
    if (!p || !orig_sid || !fallback_sid || p->tcp_state != D4_TCP_READY) return 0;
    if (record_len > D4_MAX_RECORD) return 0;
    if (qos_len > sizeof p->hosted_qos) qos_len = sizeof p->hosted_qos;
    blen = d4_enc_room_claim(orig_sid, pub_slots, priv_slots, record, record_len, qos, qos_len, body, sizeof body);
    if (blen == 0u) return 0;
    seq = tcp_queue_frame(p, D4_TYPE_ROOM_CLAIM, body, blen);
    if (seq == 0u) return 0;

    now = proto_now(p);
    memset(&p->req_create, 0, sizeof p->req_create);
    p->req_create.pending = 1;
    p->req_create.seq = seq;
    memcpy(p->req_create.sid, orig_sid, 8u);

    memset(&p->claim, 0, sizeof p->claim);
    p->claim.active = 1;
    p->claim.stage = D4_CLAIM_CLAIMING;
    memcpy(p->claim.orig_sid, orig_sid, 8u);
    memcpy(p->claim.fallback_sid, fallback_sid, 8u);
    p->claim.pub_slots = pub_slots;
    p->claim.priv_slots = priv_slots;
    p->claim.record_len = record_len;
    if (record && record_len > 0u) memcpy(p->claim.record, record, record_len);
    p->claim.qos_len = qos_len;
    if (qos && qos_len > 0u) memcpy(p->claim.qos, qos, qos_len);
    p->claim.started_ms = now;
    p->claim.last_attempt_members_gen = p->members_gen;

    p->hosted_qos_len = qos_len;
    if (qos && qos_len > 0u) memcpy(p->hosted_qos, qos, qos_len);
    return 1;
}

void d4_proto_cancel_create(D4Proto *p)
{
    if (!p) return;
    if (p->req_create.done && p->req_create.status == D4_STATUS_DONE) {
        d4_proto_room_delete(p, p->req_create.sid);
    } else if (p->req_create.pending && p->req_create.seq != 0u) {
        p->cancelled_create_pending = 1;
        p->cancelled_create_seq = p->req_create.seq;
        memcpy(p->cancelled_create_sid, p->req_create.sid, 8u);
    }
    p->req_create.pending = 0;
    p->req_create.done = 0;
    p->req_create.seq = 0u;
    p->claim.active = 0;
    p->claim.stage = D4_CLAIM_NONE;
}

int d4_proto_room_search(D4Proto *p, d4_u8 max_rooms)
{
    d4_u8 body[2];
    size_t blen;
    d4_u32 seq;
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    if (max_rooms < 1u) max_rooms = 1u;
    if (max_rooms > D4_MAX_SEARCH_ROOMS) max_rooms = D4_MAX_SEARCH_ROOMS;
    blen = d4_enc_room_search(max_rooms, body, sizeof body);
    seq = tcp_queue_frame(p, D4_TYPE_ROOM_SEARCH, body, blen);
    if (seq == 0u) return 0;
    memset(&p->req_search, 0, sizeof p->req_search);
    p->req_search.pending = 1;
    p->req_search.seq = seq;
    return 1;
}

int d4_proto_board_read(D4Proto *p, d4_u32 view, d4_u16 rating_prop, d4_u8 mode, d4_u32 start_rank,
                        d4_u64 xuid, d4_u8 rows)
{
    d4_u8 body[20];
    size_t blen, i;
    d4_u32 seq;
    if (!p || p->tcp_state != D4_TCP_READY) return -1;
    for (i = 0; i < D4_MAX_BOARD_READS && p->req_board[i].state != D4_BOARD_FREE; i++) {}
    if (i == D4_MAX_BOARD_READS) return -1;
    blen = d4_enc_board_read(view, rating_prop, mode, start_rank, xuid, rows, body, sizeof body);
    if (blen == 0u) return -1;
    seq = tcp_queue_frame(p, D4_TYPE_BOARD_READ, body, blen);
    if (seq == 0u) return -1;
    p->req_board[i].seq = seq;
    p->req_board[i].state = D4_BOARD_WAITING;
    return (int)i;
}

int d4_proto_room_join(D4Proto *p, const d4_u8 sid[8])
{
    d4_u8 body[8];
    d4_u32 seq;
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    d4_enc_sid_only(sid, body, sizeof body);
    seq = tcp_queue_frame(p, D4_TYPE_ROOM_JOIN, body, 8u);
    if (seq == 0u) return 0;
    memset(&p->req_join, 0, sizeof p->req_join);
    p->req_join.pending = 1;
    p->req_join.seq = seq;
    memcpy(p->req_join.sid, sid, 8);
    return 1;
}

int d4_proto_room_leave(D4Proto *p, const d4_u8 sid[8])
{
    d4_u8 body[8];
    if (!p || !sid || p->tcp_state != D4_TCP_READY) return 0;
    /* Host migration: suppress same-frame or post-claim ROOM_LEAVE for the room being
     * claimed or already hosted (matches PC rpo_live.cpp and closes the Core 4 -> Core 0
     * window right after ROOM_CLAIM succeeds).
     */
    if (p->claim.active && memcmp(p->claim.orig_sid, sid, 8u) == 0) {
        return 1;
    }
    if (p->has_room && p->hosting && memcmp(p->room_sid, sid, 8u) == 0) {
        return 1;
    }
    d4_enc_sid_only(sid, body, sizeof body);
    if (p->has_room && !p->hosting && memcmp(p->room_sid, sid, 8) == 0) clear_room_state(p);
    return tcp_queue_frame(p, D4_TYPE_ROOM_LEAVE, body, 8u) != 0u;
}

int d4_proto_room_delete(D4Proto *p, const d4_u8 sid[8])
{
    d4_u8 body[8];
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    d4_enc_sid_only(sid, body, sizeof body);
    if (p->has_room && memcmp(p->room_sid, sid, 8) == 0) clear_room_state(p);
    return tcp_queue_frame(p, D4_TYPE_ROOM_DELETE, body, 8u) != 0u;
}

int d4_proto_room_start(D4Proto *p, const d4_u8 sid[8])
{
    d4_u8 body[8];
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    d4_enc_sid_only(sid, body, sizeof body);
    return tcp_queue_frame(p, D4_TYPE_ROOM_START, body, 8u) != 0u;
}

int d4_proto_room_end(D4Proto *p, const d4_u8 sid[8])
{
    d4_u8 body[8];
    if (!p || p->tcp_state != D4_TCP_READY) return 0;
    d4_enc_sid_only(sid, body, sizeof body);
    return tcp_queue_frame(p, D4_TYPE_ROOM_END, body, 8u) != 0u;
}

void d4_proto_set_hosted_qos(D4Proto *p, const d4_u8 *qos, size_t qos_len)
{
    if (!p) return;
    if (qos_len > sizeof p->hosted_qos) qos_len = sizeof p->hosted_qos;
    p->hosted_qos_len = qos_len;
    if (qos && qos_len > 0u) memcpy(p->hosted_qos, qos, qos_len);
    if (p->tcp_state == D4_TCP_READY && p->has_room && p->hosting) {
        d4_u8 body[16 + 512];
        size_t blen = d4_enc_room_heartbeat(p->room_sid,
                                            (d4_u8)(p->members.count > 0 ? p->members.count : 1u),
                                            p->hosted_qos, p->hosted_qos_len,
                                            body, sizeof body);
        if (blen > 0u) tcp_queue_frame(p, D4_TYPE_ROOM_HEARTBEAT, body, blen);
        p->last_hb_ms = proto_now(p);
    }
}

int d4_proto_match_start(D4Proto *p, const d4_u8 sid[8], d4_u32 match_seq,
                         d4_u8 track, d4_u8 mode, d4_u8 rounds,
                         const d4_u64 *team_a, size_t team_a_count,
                         const d4_u64 *team_b, size_t team_b_count)
{
    d4_u8 body[64];
    size_t blen;
    if (!p || p->tcp_state != D4_TCP_READY || !p->has_room) return 0;
    blen = d4_enc_match_start(sid, match_seq, track, mode, rounds,
                              team_a, team_a_count, team_b, team_b_count, body, sizeof body);
    if (blen == 0u) return 0;
    return tcp_queue_frame(p, D4_TYPE_MATCH_START, body, blen) != 0u;
}

int d4_proto_match_result(D4Proto *p, const d4_u8 sid[8], d4_u32 match_seq, d4_u8 outcome)
{
    d4_u8 body[16];
    size_t blen;
    if (!p || p->tcp_state != D4_TCP_READY || !p->has_room) return 0;
    blen = d4_enc_match_result(sid, match_seq, outcome, body, sizeof body);
    if (blen == 0u) return 0;
    return tcp_queue_frame(p, D4_TYPE_MATCH_RESULT, body, blen) != 0u;
}

int d4_proto_send_game(D4Proto *p, d4_u32 to_number, const d4_u8 *payload, size_t len)
{
    d4_u8 out[D4_RELAY_HEADER + D4_MAX_GAME_PAYLOAD];
    size_t n;
    if (!p || !p->has_room || !payload || len == 0u || len > D4_MAX_GAME_PAYLOAD) return 0;
    if (!d4_proto_is_member(p, to_number) || to_number == p->self_number) return 0;
    n = d4_enc_udp_relay(p->room_token, p->self_number, to_number, D4_CHAN_GAME,
                         payload, len, out, sizeof out);
    if (n == 0u) return 0;
    udp_send_raw(p, out, n);
    p->counters.relays_tx++;
    return 1;
}

int d4_proto_recv_game(D4Proto *p, d4_u32 *from_out, d4_u8 *buf, size_t cap, size_t *len_out)
{
    D4GamePkt *slot;
    size_t take;
    if (!p || p->rx_count == 0u) return 0;
    slot = &p->rx_ring[p->rx_head];
    take = (size_t)slot->len;
    if (take > cap) take = cap;
    if (buf && take > 0u) memcpy(buf, slot->data, take);
    if (from_out) *from_out = slot->from;
    if (len_out) *len_out = take;
    p->rx_head = (p->rx_head + 1u) % D4_PROTO_GAME_RING;
    p->rx_count--;
    return 1;
}

void d4_proto_note_and_send_desync(D4Proto *p, const D4DesyncCheck *chk)
{
    d4_u8 pkt[D4_DESYNC_PACKET_BYTES];
    size_t i;
    if (!p || !chk) return;
    d4_desync_watch_note_ours(&p->desync_watch, chk);
    if (!p->has_room) return;
    d4_desync_pack(chk, pkt);
    for (i = 0; i < p->members.count; i++) {
        d4_u32 num = p->members.members[i].number;
        if (num != p->self_number) {
            d4_proto_send_game(p, num, pkt, sizeof pkt);
        }
    }
}

int d4_proto_is_member(const D4Proto *p, d4_u32 number)
{
    size_t i;
    if (!p || !p->has_room) return 0;
    for (i = 0; i < p->members.count; i++) {
        if (p->members.members[i].number == number) return 1;
    }
    return 0;
}

int d4_proto_peer_ping_ms(const D4Proto *p, d4_u32 number, d4_u32 *ms_out)
{
    size_t i;
    if (!p) return 0;
    for (i = 0; i < D4_MAX_MEMBERS; i++) {
        if (p->peer_rtts[i].number == number && p->peer_rtts[i].rtt.count > 0u) {
            if (ms_out) *ms_out = rtt_median(&p->peer_rtts[i].rtt);
            return 1;
        }
    }
    return 0;
}

int d4_proto_server_rtt_ms(const D4Proto *p, d4_u32 *ms_out)
{
    if (!p || p->server_rtt.count == 0u) return 0;
    if (ms_out) *ms_out = rtt_median(&p->server_rtt);
    return 1;
}
