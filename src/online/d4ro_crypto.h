/* DOA4 Crossplay Step 2 - D4RO cryptographic primitives (C89 wrapper over Monocypher).
 * Matches server/internal/wire/crypto.go and src/retail/rpo_crypto.cpp byte-for-byte.
 */
#ifndef D4RO_CRYPTO_H
#define D4RO_CRYPTO_H

#include "d4ro_types.h"

void d4_ed25519_public(const d4_u8 seed[32], d4_u8 pub_out[32]);
void d4_ed25519_sign(const d4_u8 seed[32], const d4_u8 *msg, size_t msg_len, d4_u8 sig_out[64]);
int  d4_ed25519_verify(const d4_u8 pub[32], const d4_u8 *msg, size_t msg_len, const d4_u8 sig[64]);

void d4_x25519_public(const d4_u8 secret[32], d4_u8 pub_out[32]);
/* Returns 1 on success, 0 if shared secret is all-zero. */
int  d4_x25519_shared(const d4_u8 secret[32], const d4_u8 peer_pub[32], d4_u8 shared_out[32]);

void d4_sha512(const d4_u8 *data, size_t len, d4_u8 hash_out[64]);
void d4_mac16(const d4_u8 *key, size_t key_len, const d4_u8 *msg, size_t msg_len, d4_u8 mac_out[16]);

/* D4RO handshake helpers (WIRE.md W1 / server/internal/wire/crypto.go). */
int  d4_verify_challenge(const d4_u8 server_pub[32],
                         const d4_u8 *hello_body, size_t hello_len,
                         const d4_u8 server_eph[32], const d4_u8 server_nonce[16],
                         const d4_u8 sig[64]);

int  d4_derive_session_key(const d4_u8 client_eph_sec[32], const d4_u8 server_eph_pub[32],
                           const d4_u8 *hello_body, size_t hello_len,
                           const d4_u8 *challenge_body, size_t challenge_len,
                           d4_u8 key_out[32], d4_u8 transcript_out[64]);

void d4_sign_signin(const d4_u8 player_seed[32], const d4_u8 transcript[64], d4_u8 sig_out[64]);

/* D4RO TCP frame MAC (dir = 'C' or 'S'). When key == NULL, writes 16 zero bytes. */
void d4_frame_mac(const d4_u8 *key32, d4_u8 dir, d4_u8 type, d4_u32 seq,
                  const d4_u8 *body, size_t body_len, d4_u8 mac_out[16]);

/* D4RM UDP MACs (WIRE.md W2). */
void d4_hello1_mac(const d4_u8 udp_ticket[16], d4_u32 number,
                   const d4_u8 cookie[16], d4_u32 counter, d4_u8 mac_out[16]);
void d4_udp_ping_mac(const d4_u8 udp_ticket[16], d4_u32 number, d4_u32 t_ms, d4_u8 mac_out[16]);

#endif /* D4RO_CRYPTO_H */
