/* Common types for the DOA4 port.
 *
 * Every ported game function is marked with its address in default.xex (Rev 1),
 * e.g. "823FE870", and keeps the name used in ghidra/symbols.csv. */
#pragma once
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;

/* On the 360 buffer addresses are 32-bit and "none" is 0xFFFFFFFF.
 * On PC the same values hold host pointers. */
typedef uintptr_t GuestAddr;
#define ADDR_NONE ((GuestAddr)-1)

#define FILE_NONE 0xFFFF

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Big-endian reads from loaded game data (files and the XEX image are big-endian). */
static inline u16 rd_be16(const void *p)
{
    const u8 *b = (const u8 *)p;
    return (u16)(b[0] << 8 | b[1]);
}
static inline u32 rd_be32(const void *p)
{
    const u8 *b = (const u8 *)p;
    return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
}
