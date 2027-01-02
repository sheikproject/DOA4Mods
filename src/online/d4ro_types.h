/* DOA4 Crossplay Step 2 - Portable C89 fixed-width types and endian helpers.
 * Compiles cleanly under both VS2010 Xbox 360 XDK (big-endian PPC32, /TC)
 * and host Clang/GCC/MSVC (little-endian x86-64, -std=c89).
 */
#ifndef D4RO_TYPES_H
#define D4RO_TYPES_H

#include <stddef.h>
#include <string.h>

#if defined(_MSC_VER) && !defined(__clang__)
typedef unsigned char      d4_u8;
typedef unsigned short     d4_u16;
typedef unsigned int       d4_u32;
typedef int                d4_s32;
typedef unsigned __int64   d4_u64;
typedef __int64            d4_s64;
#else
#include <stdint.h>
typedef uint8_t            d4_u8;
typedef uint16_t           d4_u16;
typedef uint32_t           d4_u32;
typedef int32_t            d4_s32;
typedef uint64_t           d4_u64;
typedef int64_t            d4_s64;
#endif

static d4_u16 d4_get_le16(const d4_u8 *p)
{
    return (d4_u16)((d4_u16)p[0] | ((d4_u16)p[1] << 8));
}

static d4_u32 d4_get_le32(const d4_u8 *p)
{
    return ((d4_u32)p[0]) |
           ((d4_u32)p[1] << 8) |
           ((d4_u32)p[2] << 16) |
           ((d4_u32)p[3] << 24);
}

static d4_u64 d4_get_le64(const d4_u8 *p)
{
    return ((d4_u64)d4_get_le32(p)) | (((d4_u64)d4_get_le32(p + 4)) << 32);
}

static void d4_put_le16(d4_u8 *p, d4_u16 v)
{
    p[0] = (d4_u8)(v & 0xFFu);
    p[1] = (d4_u8)((v >> 8) & 0xFFu);
}

static void d4_put_le32(d4_u8 *p, d4_u32 v)
{
    p[0] = (d4_u8)(v & 0xFFu);
    p[1] = (d4_u8)((v >> 8) & 0xFFu);
    p[2] = (d4_u8)((v >> 16) & 0xFFu);
    p[3] = (d4_u8)((v >> 24) & 0xFFu);
}

static void d4_put_le64(d4_u8 *p, d4_u64 v)
{
    d4_put_le32(p, (d4_u32)(v & 0xFFFFFFFFu));
    d4_put_le32(p + 4, (d4_u32)(v >> 32));
}

static d4_u16 d4_get_be16(const d4_u8 *p)
{
    return (d4_u16)(((d4_u16)p[0] << 8) | (d4_u16)p[1]);
}

static d4_u32 d4_get_be32(const d4_u8 *p)
{
    return ((d4_u32)p[0] << 24) |
           ((d4_u32)p[1] << 16) |
           ((d4_u32)p[2] << 8) |
           ((d4_u32)p[3]);
}

static d4_u64 d4_get_be64(const d4_u8 *p)
{
    return (((d4_u64)d4_get_be32(p)) << 32) | ((d4_u64)d4_get_be32(p + 4));
}

static void d4_put_be16(d4_u8 *p, d4_u16 v)
{
    p[0] = (d4_u8)((v >> 8) & 0xFFu);
    p[1] = (d4_u8)(v & 0xFFu);
}

static void d4_put_be32(d4_u8 *p, d4_u32 v)
{
    p[0] = (d4_u8)((v >> 24) & 0xFFu);
    p[1] = (d4_u8)((v >> 16) & 0xFFu);
    p[2] = (d4_u8)((v >> 8) & 0xFFu);
    p[3] = (d4_u8)(v & 0xFFu);
}

static void d4_put_be64(d4_u8 *p, d4_u64 v)
{
    d4_put_be32(p, (d4_u32)(v >> 32));
    d4_put_be32(p + 4, (d4_u32)(v & 0xFFFFFFFFu));
}

/* Constant-time byte comparison: returns 1 if equal, 0 otherwise. */
static int d4_ct_equal(const d4_u8 *a, const d4_u8 *b, size_t n)
{
    d4_u8 diff = 0;
    size_t i;
    for (i = 0; i < n; i++) diff |= (d4_u8)(a[i] ^ b[i]);
    return diff == 0;
}

#endif /* D4RO_TYPES_H */
