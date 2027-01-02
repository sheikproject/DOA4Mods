/* Minimal C89/C++98 <stdint.h> shim for VS2010 Xbox 360 XDK (PPC32 big-endian).
 * Included ONLY by build_d4ro_360.cmd via /Ithird_party\xdk_compat.
 */
#ifndef D4RO_XDK_COMPAT_STDINT_H
#define D4RO_XDK_COMPAT_STDINT_H

typedef signed char        int8_t;
typedef short              int16_t;
typedef int                int32_t;
typedef __int64            int64_t;
typedef unsigned char      uint8_t;
typedef unsigned short     uint16_t;
typedef unsigned int       uint32_t;
typedef unsigned __int64   uint64_t;

typedef signed char        int_least8_t;
typedef short              int_least16_t;
typedef int                int_least32_t;
typedef __int64            int_least64_t;
typedef unsigned char      uint_least8_t;
typedef unsigned short     uint_least16_t;
typedef unsigned int       uint_least32_t;
typedef unsigned __int64   uint_least64_t;

typedef int                int_fast8_t;
typedef int                int_fast16_t;
typedef int                int_fast32_t;
typedef __int64            int_fast64_t;
typedef unsigned int       uint_fast8_t;
typedef unsigned int       uint_fast16_t;
typedef unsigned int       uint_fast32_t;
typedef unsigned __int64   uint_fast64_t;

typedef int                intptr_t;
typedef unsigned int       uintptr_t;
typedef __int64            intmax_t;
typedef unsigned __int64   uintmax_t;

#define INT8_MIN   (-128)
#define INT8_MAX   127
#define UINT8_MAX  0xFFu
#define INT16_MIN  (-32768)
#define INT16_MAX  32767
#define UINT16_MAX 0xFFFFu
#define INT32_MIN  (-2147483647 - 1)
#define INT32_MAX  2147483647
#define UINT32_MAX 0xFFFFFFFFu
#define INT64_MIN  (-9223372036854775807i64 - 1)
#define INT64_MAX  9223372036854775807i64
#define UINT64_MAX 0xFFFFFFFFFFFFFFFFui64
#define SIZE_MAX   0xFFFFFFFFu

#define INT8_C(x)   (x)
#define INT16_C(x)  (x)
#define INT32_C(x)  (x)
#define INT64_C(x)  (x##i64)
#define UINT8_C(x)  (x##u)
#define UINT16_C(x) (x##u)
#define UINT32_C(x) (x##u)
#define UINT64_C(x) (x##ui64)

#endif /* D4RO_XDK_COMPAT_STDINT_H */
