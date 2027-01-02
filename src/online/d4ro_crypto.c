/* DOA4 Crossplay Step 2 - D4RO cryptographic primitives (plain C89 over Monocypher). */
#include "d4ro_crypto.h"
#include "third_party/monocypher.h"
#include "third_party/monocypher-ed25519.h"

static void d4_key_pair_from_seed(const d4_u8 seed[32], d4_u8 secret[64], d4_u8 pub[32])
{
    d4_u8 copy[32];
    memcpy(copy, seed, 32);
    crypto_ed25519_key_pair(secret, pub, copy); /* wipes copy */
}

void d4_ed25519_public(const d4_u8 seed[32], d4_u8 pub_out[32])
{
    d4_u8 secret[64];
    d4_key_pair_from_seed(seed, secret, pub_out);
    crypto_wipe(secret, sizeof secret);
}

void d4_ed25519_sign(const d4_u8 seed[32], const d4_u8 *msg, size_t msg_len, d4_u8 sig_out[64])
{
    d4_u8 secret[64];
    d4_u8 pub[32];
    d4_key_pair_from_seed(seed, secret, pub);
    crypto_ed25519_sign(sig_out, secret, msg, msg_len);
    crypto_wipe(secret, sizeof secret);
}

int d4_ed25519_verify(const d4_u8 pub[32], const d4_u8 *msg, size_t msg_len, const d4_u8 sig[64])
{
    return crypto_ed25519_check(sig, pub, msg, msg_len) == 0;
}

void d4_x25519_public(const d4_u8 secret[32], d4_u8 pub_out[32])
{
    crypto_x25519_public_key(pub_out, secret);
}

int d4_x25519_shared(const d4_u8 secret[32], const d4_u8 peer_pub[32], d4_u8 shared_out[32])
{
    d4_u8 shared[32];
    d4_u8 acc = 0;
    size_t i;
    crypto_x25519(shared, secret, peer_pub);
    for (i = 0; i < 32; i++) acc |= shared[i];
    if (acc == 0) {
        memset(shared_out, 0, 32);
        return 0;
    }
    memcpy(shared_out, shared, 32);
    crypto_wipe(shared, sizeof shared);
    return 1;
}

void d4_sha512(const d4_u8 *data, size_t len, d4_u8 hash_out[64])
{
    crypto_sha512(hash_out, data, len);
}

void d4_mac16(const d4_u8 *key, size_t key_len, const d4_u8 *msg, size_t msg_len, d4_u8 mac_out[16])
{
    d4_u8 full[64];
    crypto_sha512_hmac(full, key, key_len, msg, msg_len);
    memcpy(mac_out, full, 16);
    crypto_wipe(full, sizeof full);
}

int d4_verify_challenge(const d4_u8 server_pub[32],
                        const d4_u8 *hello_body, size_t hello_len,
                        const d4_u8 server_eph[32], const d4_u8 server_nonce[16],
                        const d4_u8 sig[64])
{
    /* "D4RO-srv-v1" (11) + hello_body (<= 96) + server_eph (32) + server_nonce (16) */
    d4_u8 msg[256];
    size_t pos = 0;
    if (hello_len > 192u) return 0;
    memcpy(msg + pos, "D4RO-srv-v1", 11); pos += 11;
    memcpy(msg + pos, hello_body, hello_len); pos += hello_len;
    memcpy(msg + pos, server_eph, 32); pos += 32;
    memcpy(msg + pos, server_nonce, 16); pos += 16;
    return d4_ed25519_verify(server_pub, msg, pos, sig);
}

int d4_derive_session_key(const d4_u8 client_eph_sec[32], const d4_u8 server_eph_pub[32],
                          const d4_u8 *hello_body, size_t hello_len,
                          const d4_u8 *challenge_body, size_t challenge_len,
                          d4_u8 key_out[32], d4_u8 transcript_out[64])
{
    d4_u8 shared[32];
    d4_u8 key_full[64];
    crypto_sha512_ctx ctx;

    if (!d4_x25519_shared(client_eph_sec, server_eph_pub, shared)) {
        return 0;
    }

    crypto_sha512_init(&ctx);
    crypto_sha512_update(&ctx, hello_body, hello_len);
    crypto_sha512_update(&ctx, challenge_body, challenge_len);
    crypto_sha512_final(&ctx, transcript_out);

    crypto_sha512_init(&ctx);
    crypto_sha512_update(&ctx, shared, 32);
    crypto_sha512_update(&ctx, transcript_out, 64);
    crypto_sha512_final(&ctx, key_full);

    memcpy(key_out, key_full, 32);
    crypto_wipe(shared, sizeof shared);
    crypto_wipe(key_full, sizeof key_full);
    return 1;
}

void d4_sign_signin(const d4_u8 player_seed[32], const d4_u8 transcript[64], d4_u8 sig_out[64])
{
    d4_u8 msg[11 + 64];
    memcpy(msg, "D4RO-cli-v1", 11);
    memcpy(msg + 11, transcript, 64);
    d4_ed25519_sign(player_seed, msg, sizeof msg, sig_out);
}

void d4_frame_mac(const d4_u8 *key32, d4_u8 dir, d4_u8 type, d4_u32 seq,
                  const d4_u8 *body, size_t body_len, d4_u8 mac_out[16])
{
    d4_u8 hdr[6];
    d4_u8 full[64];
    crypto_sha512_hmac_ctx ctx;

    if (!key32) {
        memset(mac_out, 0, 16);
        return;
    }
    hdr[0] = dir;
    d4_put_le32(hdr + 1, seq);
    hdr[5] = type;

    crypto_sha512_hmac_init(&ctx, key32, 32);
    crypto_sha512_hmac_update(&ctx, hdr, sizeof hdr);
    if (body && body_len > 0) {
        crypto_sha512_hmac_update(&ctx, body, body_len);
    }
    crypto_sha512_hmac_final(&ctx, full);
    memcpy(mac_out, full, 16);
    crypto_wipe(full, sizeof full);
}

void d4_hello1_mac(const d4_u8 udp_ticket[16], d4_u32 number,
                   const d4_u8 cookie[16], d4_u32 counter, d4_u8 mac_out[16])
{
    d4_u8 msg[9 + 4 + 16 + 4];
    memcpy(msg, "udp-hello", 9);
    d4_put_le32(msg + 9, number);
    memcpy(msg + 13, cookie, 16);
    d4_put_le32(msg + 29, counter);
    d4_mac16(udp_ticket, 16, msg, sizeof msg, mac_out);
}

void d4_udp_ping_mac(const d4_u8 udp_ticket[16], d4_u32 number, d4_u32 t_ms, d4_u8 mac_out[16])
{
    d4_u8 msg[8 + 4 + 4];
    memcpy(msg, "udp-ping", 8);
    d4_put_le32(msg + 8, number);
    d4_put_le32(msg + 12, t_ms);
    d4_mac16(udp_ticket, 16, msg, sizeof msg, mac_out);
}
