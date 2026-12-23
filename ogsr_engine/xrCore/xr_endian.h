#pragma once
// Little-Endian <-> Host byte-order conversion helpers (zero-cost on x86/ARM, bswap on Big-Endian PS3 PPU)
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include <cstdint>
#include <cstring>

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define XR_BIG_ENDIAN 1
#else
#define XR_BIG_ENDIAN 0
#endif

inline uint16_t xr_le16(uint16_t v)
{
#if XR_BIG_ENDIAN
    return __builtin_bswap16(v);
#else
    return v;
#endif
}

inline int16_t xr_les16(int16_t v) { return (int16_t)xr_le16((uint16_t)v); }

inline uint32_t xr_le32(uint32_t v)
{
#if XR_BIG_ENDIAN
    return __builtin_bswap32(v);
#else
    return v;
#endif
}

inline int32_t xr_les32(int32_t v) { return (int32_t)xr_le32((uint32_t)v); }

inline uint64_t xr_le64(uint64_t v)
{
#if XR_BIG_ENDIAN
    return __builtin_bswap64(v);
#else
    return v;
#endif
}

inline int64_t xr_les64(int64_t v) { return (int64_t)xr_le64((uint64_t)v); }

inline float xr_lef32(float v)
{
#if XR_BIG_ENDIAN
    uint32_t u;
    memcpy(&u, &v, 4);
    u = __builtin_bswap32(u);
    memcpy(&v, &u, 4);
#endif
    return v;
}

inline double xr_lef64(double v)
{
#if XR_BIG_ENDIAN
    uint64_t u;
    memcpy(&u, &v, 8);
    u = __builtin_bswap64(u);
    memcpy(&v, &u, 8);
#endif
    return v;
}

inline uint16_t xr_read_le16(const void* p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    return xr_le16(v);
}

inline uint32_t xr_read_le32(const void* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return xr_le32(v);
}

inline uint64_t xr_read_le64(const void* p)
{
    uint64_t v;
    memcpy(&v, p, 8);
    return xr_le64(v);
}

inline float xr_read_lef32(const void* p)
{
    uint32_t u = xr_read_le32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

inline void xr_write_le16(void* p, uint16_t v)
{
    v = xr_le16(v);
    memcpy(p, &v, 2);
}

inline void xr_write_le32(void* p, uint32_t v)
{
    v = xr_le32(v);
    memcpy(p, &v, 4);
}

inline void xr_write_le64(void* p, uint64_t v)
{
    v = xr_le64(v);
    memcpy(p, &v, 8);
}

inline void xr_write_lef32(void* p, float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    xr_write_le32(p, u);
}
