/* DOA4 Crossplay Step 3 - Production config defaults, INI overrides, gamertag
 * sanitization, and refusal reconnect backoff (strict C89).
 */
#include "d4ro_config.h"
#include <stdlib.h>

/* Production server Ed25519 public key:
 * 981820baf3521feb9f1711fbd8329836d2160248a704028d4cd58913b582fc81 */
static const d4_u8 k_prod_server_pub[32] = {
    0x98u, 0x18u, 0x20u, 0xBAu, 0xF3u, 0x52u, 0x1Fu, 0xEBu,
    0x9Fu, 0x17u, 0x11u, 0xFBu, 0xD8u, 0x32u, 0x98u, 0x36u,
    0xD2u, 0x16u, 0x02u, 0x48u, 0xA7u, 0x04u, 0x02u, 0x8Du,
    0x4Cu, 0xD5u, 0x89u, 0x13u, 0xB5u, 0x82u, 0xFCu, 0x81u
};

static int cfg_parse_hex32(const char *s, d4_u8 out[32])
{
    size_t i;
    if (!s || strlen(s) != 64u) return 0;
    for (i = 0; i < 32u; i++) {
        unsigned hi, lo;
        char c0 = s[i * 2u];
        char c1 = s[i * 2u + 1u];
        if (c0 >= '0' && c0 <= '9') hi = (unsigned)(c0 - '0');
        else if (c0 >= 'a' && c0 <= 'f') hi = (unsigned)(c0 - 'a' + 10);
        else if (c0 >= 'A' && c0 <= 'F') hi = (unsigned)(c0 - 'A' + 10);
        else return 0;
        if (c1 >= '0' && c1 <= '9') lo = (unsigned)(c1 - '0');
        else if (c1 >= 'a' && c1 <= 'f') lo = (unsigned)(c1 - 'a' + 10);
        else if (c1 >= 'A' && c1 <= 'F') lo = (unsigned)(c1 - 'A' + 10);
        else return 0;
        out[i] = (d4_u8)((hi << 4) | lo);
    }
    return 1;
}

static void cfg_trim_ws(char *s)
{
    char *p = s;
    size_t n;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1u);
    n = strlen(s);
    while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t' || s[n - 1u] == '\r' || s[n - 1u] == '\n')) {
        s[--n] = '\0';
    }
}

void d4_config_init_defaults(D4IniConfig *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof *cfg);
    strcpy(cfg->server_host, D4_DEFAULT_SERVER_HOST);
    cfg->server_port = D4_DEFAULT_SERVER_PORT;
    memcpy(cfg->server_pub, k_prod_server_pub, 32u);
    cfg->has_server_pub = 1;
    strcpy(cfg->build_id, D4_DEFAULT_BUILD_ID);
    strcpy(cfg->gamertag, D4_DEFAULT_GAMERTAG);
    cfg->has_custom_gamertag = 0;
    cfg->log_verbose = 0;
}

void d4_sanitize_gamertag(const char *in, char out[D4_MAX_NAME + 1])
{
    size_t i, o = 0u;
    if (!out) return;
    for (i = 0u; in && in[i] && o < D4_MAX_NAME; i++) {
        unsigned char c = (unsigned char)in[i];
        int is_alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (is_alnum) {
            out[o++] = (char)c;
        } else if (c == ' ') {
            /* No leading space and no consecutive spaces (matches server/internal/names). */
            if (o > 0u && out[o - 1u] != ' ') {
                out[o++] = ' ';
            }
        }
    }
    while (o > 0u && out[o - 1u] == ' ') o--;
    out[o] = '\0';
    if (o == 0u) strcpy(out, D4_DEFAULT_GAMERTAG);
}

int d4_config_apply_ini(D4IniConfig *cfg, const char *ini_text)
{
    const char *p;
    if (!cfg) return 0;
    if (!ini_text) return cfg->server_host[0] != '\0' && cfg->has_server_pub;

    p = ini_text;
    while (*p) {
        char line[256];
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char *eq;

        if (len >= sizeof line) len = sizeof line - 1u;
        memcpy(line, p, len);
        line[len] = '\0';
        p = nl ? (nl + 1) : (p + strlen(p));

        cfg_trim_ws(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;
        eq = strchr(line, '=');
        if (!eq) continue;

        {
            char *key = line;
            char *val = eq + 1;
            *eq = '\0';
            cfg_trim_ws(key);
            cfg_trim_ws(val);

            if (strcmp(key, "server") == 0 && val[0] != '\0') {
                strncpy(cfg->server_host, val, sizeof cfg->server_host - 1u);
                cfg->server_host[sizeof cfg->server_host - 1u] = '\0';
            } else if (strcmp(key, "port") == 0) {
                int port_val = atoi(val);
                if (port_val > 0 && port_val <= 65535) {
                    cfg->server_port = (d4_u16)port_val;
                }
            } else if (strcmp(key, "server_key") == 0) {
                if (cfg_parse_hex32(val, cfg->server_pub)) {
                    cfg->has_server_pub = 1;
                }
            } else if (strcmp(key, "build_id") == 0 && val[0] != '\0') {
                strncpy(cfg->build_id, val, D4_MAX_BUILD_ID);
                cfg->build_id[D4_MAX_BUILD_ID] = '\0';
            } else if (strcmp(key, "gamertag") == 0 && val[0] != '\0') {
                d4_sanitize_gamertag(val, cfg->gamertag);
                cfg->has_custom_gamertag = 1;
            } else if (strcmp(key, "verbose") == 0) {
                cfg->log_verbose = atoi(val) != 0;
            }
        }
    }
    return cfg->server_host[0] != '\0' && cfg->has_server_pub;
}

d4_u32 d4_reconnect_backoff_ms(d4_u8 refuse_code)
{
    switch (refuse_code) {
    case 1u: /* RefuseBuild: halt until update/restart */
    case 2u: /* RefuseBanned / Name refused: halt */
    case 5u: /* RefuseProto: halt */
        return 0u;
    case 3u: /* RefuseFull: 30 s backoff */
        return 30000u;
    default: /* Normal disconnect (0) or transient error: 3 s retry */
        return 3000u;
    }
}
