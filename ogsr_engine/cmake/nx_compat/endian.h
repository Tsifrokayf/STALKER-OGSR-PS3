// newlib (devkitA64) has BSD's <sys/endian.h> but no glibc-style <endian.h>. libsquashfs's compat.h
// includes <endian.h> for htole*/le*toh on anything that is not BSD/macOS; this forwards it.
// Only put on the include path for the Switch build (see libsquashfs/CMakeLists.txt).
#pragma once
#ifdef __vita__
#include <stdint.h>
#include <machine/endian.h>
#ifndef htole16
#define htole16(x) ((uint16_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le64toh(x) ((uint64_t)(x))
#define htobe16(x) __builtin_bswap16((uint16_t)(x))
#define be16toh(x) __builtin_bswap16((uint16_t)(x))
#define htobe32(x) __builtin_bswap32((uint32_t)(x))
#define be32toh(x) __builtin_bswap32((uint32_t)(x))
#define htobe64(x) __builtin_bswap64((uint64_t)(x))
#define be64toh(x) __builtin_bswap64((uint64_t)(x))
#endif
#else
#include <sys/endian.h>
#endif
