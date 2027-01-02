/* DOA4 Crossplay Step 3 - Production config defaults, INI overrides, gamertag
 * sanitization, and refusal reconnect backoff (strict C89, host-testable).
 */
#ifndef D4RO_CONFIG_H
#define D4RO_CONFIG_H

#include "d4ro_types.h"
#include "d4ro_wire.h"

#define D4_DEFAULT_SERVER_HOST "doa4online.duckdns.org"
#define D4_DEFAULT_SERVER_PORT 7400u
#define D4_DEFAULT_BUILD_ID    "360-rev1-1"
#define D4_DEFAULT_GAMERTAG    "Xbox360Player"

typedef struct {
    char   server_host[128];
    d4_u16 server_port;
    d4_u8  server_pub[32];
    int    has_server_pub;
    char   build_id[D4_MAX_BUILD_ID + 1];
    char   gamertag[D4_MAX_NAME + 1];
    int    has_custom_gamertag;
    int    log_verbose;
} D4IniConfig;

/* Populates cfg with baked production defaults (doa4online.duckdns.org:7400 +
 * production Ed25519 pubkey + build_id "360-rev1-1", has_custom_gamertag = 0). */
void   d4_config_init_defaults(D4IniConfig *cfg);

/* Applies optional key=value INI overrides onto an already-initialized cfg.
 * Sets has_custom_gamertag = 1 only when gamertag= is explicitly provided.
 * Returns 1 if cfg has a non-empty server_host and server_pub, 0 otherwise. */
int    d4_config_apply_ini(D4IniConfig *cfg, const char *ini_text);

/* Sanitizes a gamertag to match server/internal/names rules:
 * 1..15 bytes of A-Z, a-z, 0-9, single internal spaces; no leading/trailing space.
 * Falls back to "Xbox360Player" if empty after sanitization. */
void   d4_sanitize_gamertag(const char *in, char out[D4_MAX_NAME + 1]);

/* Reconnect backoff policy in ms:
 *   code 1 (RefuseBuild)  -> 0 (halt)
 *   code 2 (RefuseBanned) -> 0 (halt)
 *   code 5 (RefuseProto)  -> 0 (halt)
 *   code 3 (RefuseFull)   -> 30000 (30 s backoff)
 *   code 0 / other        -> 3000  (3 s retry)
 */
d4_u32 d4_reconnect_backoff_ms(d4_u8 refuse_code);

#endif /* D4RO_CONFIG_H */
