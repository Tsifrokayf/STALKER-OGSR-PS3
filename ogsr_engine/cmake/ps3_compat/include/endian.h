/* PlayStation 3 (Cell PPU Big-Endian, newlib) POSIX/Linux <endian.h> shim.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#ifndef _PS3_COMPAT_ENDIAN_H
#define _PS3_COMPAT_ENDIAN_H

#include <machine/endian.h>
#include <stdint.h>

#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#ifndef __BIG_ENDIAN
#define __BIG_ENDIAN 4321
#endif
#ifndef __BYTE_ORDER
#define __BYTE_ORDER __BIG_ENDIAN
#endif

#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN __LITTLE_ENDIAN
#endif
#ifndef BIG_ENDIAN
#define BIG_ENDIAN __BIG_ENDIAN
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER __BYTE_ORDER
#endif

#define htobe16(x) ((uint16_t)(x))
#define htole16(x) __builtin_bswap16((uint16_t)(x))
#define be16toh(x) ((uint16_t)(x))
#define le16toh(x) __builtin_bswap16((uint16_t)(x))

#define htobe32(x) ((uint32_t)(x))
#define htole32(x) __builtin_bswap32((uint32_t)(x))
#define be32toh(x) ((uint32_t)(x))
#define le32toh(x) __builtin_bswap32((uint32_t)(x))

#define htobe64(x) ((uint64_t)(x))
#define htole64(x) __builtin_bswap64((uint64_t)(x))
#define be64toh(x) ((uint64_t)(x))
#define le64toh(x) __builtin_bswap64((uint64_t)(x))

#endif /* _PS3_COMPAT_ENDIAN_H */
