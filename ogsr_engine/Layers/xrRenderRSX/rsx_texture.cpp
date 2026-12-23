// PlayStation 3 RSX Texture Manager: native hardware S3TC (DXT1/DXT3/DXT5) full mipchains,
// trilinear + anisotropic filtering, combined X-Ray lightmaps, 2048px terrain & skybox loader.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_texture.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

extern "C" void xr_ps3_vram_spill_pause(int paused);

namespace RsxRender
{

namespace
{

constexpr u32 kDDSMagic      = 0x20534444u; // "DDS "
constexpr u32 kFourCC_DXT1   = 0x31545844u; // "DXT1"
constexpr u32 kFourCC_DXT3   = 0x33545844u; // "DXT3"
constexpr u32 kFourCC_DXT5   = 0x35545844u; // "DXT5"
constexpr u32 kDDPF_FOURCC   = 0x00000004u;
constexpr u32 kDDPF_RGB      = 0x00000040u;
constexpr u32 kDDSCAPS2_CUBE = 0x00000200u;

// PS3 has ~249 MB GDDR3 VRAM; leave plenty of room for FB+Z (10.5MB), scratch (8MB) & level VB/IB (40MB)
constexpr size_t kPs3VramSoftCap = 148u << 20;

constexpr u32 kRemapARGB = GCM_TEXTURE_REMAP_MODE(
    GCM_TEXTURE_REMAP_ORDER_XYXY,
    GCM_TEXTURE_REMAP_COLOR_A, GCM_TEXTURE_REMAP_COLOR_R, GCM_TEXTURE_REMAP_COLOR_G, GCM_TEXTURE_REMAP_COLOR_B,
    GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP);

struct DDSPixelFormat
{
    u32 size;
    u32 flags;
    u32 fourCC;
    u32 rgbBitCount;
    u32 rMask;
    u32 gMask;
    u32 bMask;
    u32 aMask;
};

struct DDSHeader
{
    u32            size;
    u32            flags;
    u32            height;
    u32            width;
    u32            pitchOrLinearSize;
    u32            depth;
    u32            mipMapCount;
    u32            reserved1[11];
    DDSPixelFormat ddspf;
    u32            caps;
    u32            caps2;
    u32            caps3;
    u32            caps4;
    u32            reserved2;
};

static bool ReadDDSHeaderLE(IReader* R, DDSHeader& hdr)
{
    if (!R || R->elapsed() < 124)
        return false;
    u32 words[31];
    R->r(words, sizeof(words));
    for (int i = 0; i < 31; ++i)
        words[i] = xr_le32(words[i]);
    memcpy(&hdr, words, sizeof(hdr));
    return (hdr.size == 124 && hdr.width > 0 && hdr.height > 0);
}

static inline bool IsPowerOfTwo(u32 v)
{
    return v >= 4 && ((v & (v - 1u)) == 0);
}

static inline u8 AnisoEnumFromInt(int a)
{
    if (a >= 8) return GCM_TEXTURE_MAX_ANISO_8;
    if (a >= 4) return GCM_TEXTURE_MAX_ANISO_4;
    if (a >= 2) return GCM_TEXTURE_MAX_ANISO_2;
    return GCM_TEXTURE_MAX_ANISO_1;
}

std::string NormalizeTexName(const char* raw)
{
    if (!raw || !raw[0]) return {};
    std::string s = raw;
    for (char& c : s)
    {
        if (c == '/') c = '\\';
        c = (char)std::tolower((unsigned char)c);
    }
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".dds") == 0)
        s.resize(s.size() - 4);
    return s;
}

size_t CalcMipSize(u32 w, u32 h, u32 blockBytes, u32 bppBytes)
{
    if (blockBytes > 0)
    {
        const u32 bw = (w + 3u) / 4u;
        const u32 bh = (h + 3u) / 4u;
        return size_t(bw ? bw : 1u) * size_t(bh ? bh : 1u) * size_t(blockBytes);
    }
    return size_t(w ? w : 1u) * size_t(h ? h : 1u) * size_t(bppBytes);
}

static bool UploadLinearARGB(RsxTexHandle& dst, const u8* rgba, u32 w, u32 h, bool clamp)
{
    if (!rgba || w == 0 || h == 0 || !EnsureInitialized())
        return false;
    const u32 pitch = w * 4u;
    const u32 total = pitch * h;
    RsxGpuBuffer buf = GetDevice().AllocStaticBuffer(nullptr, total, 128);
    if (!buf.valid())
        return false;

    u32* out = static_cast<u32*>(buf.ptr);
    const size_t n = size_t(w) * size_t(h);
    for (size_t i = 0; i < n; ++i)
    {
        const u32 r = rgba[i * 4 + 0];
        const u32 g = rgba[i * 4 + 1];
        const u32 b = rgba[i * 4 + 2];
        const u32 a = rgba[i * 4 + 3];
        out[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }

    dst.vramPtr  = buf.ptr;
    dst.width    = w;
    dst.height   = h;
    dst.memBytes = buf.size;
    dst.wrap     = clamp ? GCM_TEXTURE_CLAMP_TO_EDGE : GCM_TEXTURE_REPEAT;
    dst.minFilt  = GCM_TEXTURE_LINEAR;
    dst.magFilt  = GCM_TEXTURE_LINEAR;
    dst.maxAniso = GCM_TEXTURE_MAX_ANISO_1;
    dst.mipCount = 1;

    dst.gcm = {};
    dst.gcm.format    = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN | GCM_TEXTURE_FORMAT_NRM;
    dst.gcm.mipmap    = 1;
    dst.gcm.dimension = GCM_TEXTURE_DIMS_2D;
    dst.gcm.cubemap   = GCM_FALSE;
    dst.gcm.remap     = kRemapARGB;
    dst.gcm.width     = u16(w);
    dst.gcm.height    = u16(h);
    dst.gcm.depth     = 1;
    dst.gcm.location  = GCM_LOCATION_RSX;
    dst.gcm.pitch     = pitch;
    dst.gcm.offset    = buf.offset;
    dst.valid         = true;

    GetDevice().InvalidateTexCache();
    return true;
}

static bool UploadDXTToRSX(RsxTexHandle& dst, const u8* dxtBytes, size_t totalBytes,
                           u32 w, u32 h, u8 gcmDxtFmt, u32 blockBytes, u32 mipCount, bool clamp)
{
    if (!dxtBytes || totalBytes == 0 || w == 0 || h == 0 || !EnsureInitialized())
        return false;

    const bool pot = IsPowerOfTwo(w) && IsPowerOfTwo(h);
    const u32 useMips = pot ? std::max(1u, std::min(mipCount, 12u)) : 1u;

    // Calculate exact contiguous byte size for the mip levels we actually upload
    size_t copyBytes = 0;
    u32 mw = w, mh = h;
    for (u32 m = 0; m < useMips; ++m)
    {
        copyBytes += CalcMipSize(mw, mh, blockBytes, 0);
        mw = std::max(1u, mw >> 1);
        mh = std::max(1u, mh >> 1);
    }
    if (copyBytes > totalBytes)
        copyBytes = CalcMipSize(w, h, blockBytes, 0);

    RsxGpuBuffer buf = GetDevice().AllocStaticBuffer(dxtBytes, u32(copyBytes), 128);
    if (!buf.valid())
        return false;

    dst.vramPtr  = buf.ptr;
    dst.width    = w;
    dst.height   = h;
    dst.memBytes = buf.size;
    dst.wrap     = clamp ? GCM_TEXTURE_CLAMP_TO_EDGE : GCM_TEXTURE_REPEAT;
    dst.mipCount = u8(copyBytes == CalcMipSize(w, h, blockBytes, 0) ? 1u : useMips);
    dst.minFilt  = (dst.mipCount > 1) ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR;
    dst.magFilt  = GCM_TEXTURE_LINEAR;
    dst.maxAniso = (dst.mipCount > 1) ? AnisoEnumFromInt(g_ps3_aniso) : GCM_TEXTURE_MAX_ANISO_1;

    dst.gcm = {};
    // Note: RSX DXT1/DXT3/DXT5 blocks are always in standard linear 4x4 block order even with SWZ bit (0x00)!
    // Power-of-two textures use SWZ (0x00) to unlock full hardware mipmap chains; NPOT textures use LIN (0x20).
    dst.gcm.format    = u8(gcmDxtFmt | (pot ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN) | GCM_TEXTURE_FORMAT_NRM);
    dst.gcm.mipmap    = dst.mipCount;
    dst.gcm.dimension = GCM_TEXTURE_DIMS_2D;
    dst.gcm.cubemap   = GCM_FALSE;
    dst.gcm.remap     = kRemapARGB;
    dst.gcm.width     = u16(w);
    dst.gcm.height    = u16(h);
    dst.gcm.depth     = 1;
    dst.gcm.location  = GCM_LOCATION_RSX;
    dst.gcm.pitch     = pot ? 0u : (((w + 3u) / 4u) * blockBytes);
    dst.gcm.offset    = buf.offset;
    dst.valid         = true;

    GetDevice().InvalidateTexCache();
    return true;
}

// Compact DXT1/DXT3/DXT5 software decoder used ONLY for small level lightmaps & terrain detail
bool DecodeDDSLevelToRGBA(const char* lmapName, u32 maxDim, xr_vector<u8>& outRgba, u32& outW, u32& outH)
{
    if (!lmapName || !lmapName[0])
        return false;
    string_path fn{};
    if (!FS.exist(fn, "$level$", lmapName, ".dds") && !FS.exist(fn, "$game_textures$", lmapName, ".dds"))
        return false;

    IReader* R = FS.r_open(fn);
    if (!R || R->length() < 128)
    {
        if (R) FS.r_close(R);
        return false;
    }

    const u32 magic = R->r_u32();
    DDSHeader hdr{};
    if (magic != kDDSMagic || !ReadDDSHeaderLE(R, hdr))
    {
        FS.r_close(R);
        return false;
    }

    u32 mipCount = hdr.mipMapCount > 0 ? hdr.mipMapCount : 1u;
    u32 fourCC = (hdr.ddspf.flags & kDDPF_FOURCC) ? hdr.ddspf.fourCC : 0u;
    u32 blockBytes = 0, bppBytes = 0;
    if (fourCC == kFourCC_DXT1) blockBytes = 8;
    else if (fourCC == kFourCC_DXT3 || fourCC == kFourCC_DXT5) blockBytes = 16;
    else if ((hdr.ddspf.flags & kDDPF_RGB) && (hdr.ddspf.rgbBitCount == 32 || hdr.ddspf.rgbBitCount == 24))
        bppBytes = hdr.ddspf.rgbBitCount / 8;
    else
    {
        FS.r_close(R);
        return false;
    }

    u32 w = hdr.width, h = hdr.height;
    u32 skip = 0;
    while (skip + 1 < mipCount && (w > maxDim || h > maxDim) && w >= 8 && h >= 8)
    {
        const size_t sz = CalcMipSize(w, h, blockBytes, bppBytes);
        if (R->elapsed() <= int(sz)) break;
        R->advance(int(sz));
        w = std::max(4u, w >> 1);
        h = std::max(4u, h >> 1);
        ++skip;
    }

    const size_t need = CalcMipSize(w, h, blockBytes, bppBytes);
    if (R->elapsed() < int(need))
    {
        FS.r_close(R);
        return false;
    }

    outW = w;
    outH = h;
    outRgba.assign(size_t(w) * size_t(h) * 4u, 255u);
    const u8* src = static_cast<const u8*>(R->pointer());

    if (blockBytes > 0)
    {
        const u32 bw = (w + 3u) / 4u;
        const u32 bh = (h + 3u) / 4u;
        auto unpack565 = [](u16 c, u8& r, u8& g, u8& b) {
            r = u8(((c >> 11) & 31) * 255 / 31);
            g = u8(((c >> 5)  & 63) * 255 / 63);
            b = u8((c & 31)         * 255 / 31);
        };

        for (u32 by = 0; by < bh; ++by)
        {
            for (u32 bx = 0; bx < bw; ++bx)
            {
                const u8* blk = src + (size_t(by) * bw + bx) * blockBytes;
                u8 alpha[16];
                for (int i = 0; i < 16; ++i) alpha[i] = 255;

                const u8* cblk = blk;
                if (fourCC == kFourCC_DXT5)
                {
                    u8 a0 = blk[0], a1 = blk[1];
                    u8 lut[8];
                    lut[0] = a0; lut[1] = a1;
                    if (a0 > a1)
                    {
                        for (int k = 1; k <= 6; ++k)
                            lut[k + 1] = u8(((7 - k) * a0 + k * a1) / 7);
                    }
                    else
                    {
                        for (int k = 1; k <= 4; ++k)
                            lut[k + 1] = u8(((5 - k) * a0 + k * a1) / 5);
                        lut[6] = 0;
                        lut[7] = 255;
                    }
                    u64 bits = 0;
                    for (int k = 0; k < 6; ++k)
                        bits |= u64(blk[2 + k]) << (8 * k);
                    for (int i = 0; i < 16; ++i)
                        alpha[i] = lut[(bits >> (3 * i)) & 7u];
                    cblk = blk + 8;
                }
                else if (fourCC == kFourCC_DXT3)
                {
                    for (int i = 0; i < 16; ++i)
                    {
                        const u8 b4 = (blk[i / 2] >> ((i & 1) * 4)) & 0x0Fu;
                        alpha[i] = u8(b4 * 17);
                    }
                    cblk = blk + 8;
                }

                const u16 c0 = u16(cblk[0] | (cblk[1] << 8));
                const u16 c1 = u16(cblk[2] | (cblk[3] << 8));
                u8 rgb[4][3]{};
                unpack565(c0, rgb[0][0], rgb[0][1], rgb[0][2]);
                unpack565(c1, rgb[1][0], rgb[1][1], rgb[1][2]);
                if (c0 > c1 || fourCC != kFourCC_DXT1)
                {
                    for (int ch = 0; ch < 3; ++ch)
                    {
                        rgb[2][ch] = u8((2 * rgb[0][ch] + rgb[1][ch]) / 3);
                        rgb[3][ch] = u8((rgb[0][ch] + 2 * rgb[1][ch]) / 3);
                    }
                }
                else
                {
                    for (int ch = 0; ch < 3; ++ch)
                    {
                        rgb[2][ch] = u8((rgb[0][ch] + rgb[1][ch]) / 2);
                        rgb[3][ch] = 0;
                    }
                }
                const u32 idx = u32(cblk[4]) | (u32(cblk[5]) << 8) | (u32(cblk[6]) << 16) | (u32(cblk[7]) << 24);
                for (u32 py = 0; py < 4; ++py)
                {
                    const u32 y = by * 4 + py;
                    if (y >= h) continue;
                    for (u32 px = 0; px < 4; ++px)
                    {
                        const u32 x = bx * 4 + px;
                        if (x >= w) continue;
                        const u32 pi = py * 4 + px;
                        const u32 ci = (idx >> (2 * pi)) & 3u;
                        u8* dst = &outRgba[(size_t(y) * w + x) * 4u];
                        dst[0] = rgb[ci][0];
                        dst[1] = rgb[ci][1];
                        dst[2] = rgb[ci][2];
                        dst[3] = alpha[pi];
                    }
                }
            }
        }
    }
    else
    {
        const bool swapBR = (hdr.ddspf.bMask == 0x000000FFu);
        for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i)
        {
            const u8 c0 = src[i * bppBytes + 0];
            const u8 c1 = src[i * bppBytes + 1];
            const u8 c2 = src[i * bppBytes + 2];
            const u8 c3 = (bppBytes == 4) ? src[i * bppBytes + 3] : 255u;
            outRgba[i * 4 + 0] = swapBR ? c2 : c0;
            outRgba[i * 4 + 1] = c1;
            outRgba[i * 4 + 2] = swapBR ? c0 : c2;
            outRgba[i * 4 + 3] = c3;
        }
    }

    FS.r_close(R);
    return true;
}

} // namespace

CRsxTexture::~CRsxTexture()
{
    Unload();
}

void CRsxTexture::Unload()
{
    m_PendingUpload.store(false, std::memory_order_release);
    if (m_Tex.vramPtr)
    {
        GetDevice().DeferFreeVram(m_Tex.vramPtr, m_Tex.memBytes);
        m_Tex = {};
    }
    m_MemBytes.store(0u, std::memory_order_relaxed);
}

void CRsxTexture::CreateFromRGBA(const void* rgba, u32 w, u32 h, bool clamp)
{
    Unload();
    if (!rgba || w == 0 || h == 0)
        return;
    if (!UploadLinearARGB(m_Tex, static_cast<const u8*>(rgba), w, h, clamp))
        return;
    m_OrigWidth = w;
    m_OrigHeight = h;
    m_HasAlpha = true;
    m_MemBytes.store(m_Tex.memBytes, std::memory_order_relaxed);
}

bool CRsxTexture::LoadDDS(IReader* R, bool allowDownscale)
{
    if (!R || R->length() < 128)
        return false;

    if (R->r_u32() != kDDSMagic)
        return false;

    DDSHeader hdr{};
    if (!ReadDDSHeaderLE(R, hdr))
        return false;

    const u32 mipCount = hdr.mipMapCount > 0 ? hdr.mipMapCount : 1u;
    m_OrigWidth = hdr.width;
    m_OrigHeight = hdr.height;

    u8 gcmDxtFmt = 0;
    u32 blockBytes = 0;
    u32 bppBytes = 0;
    bool swapBR = false;

    if (hdr.ddspf.flags & kDDPF_FOURCC)
    {
        switch (hdr.ddspf.fourCC)
        {
        case kFourCC_DXT1: gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT1;  blockBytes = 8;  m_HasAlpha = false; break;
        case kFourCC_DXT3: gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT23; blockBytes = 16; m_HasAlpha = true;  break;
        case kFourCC_DXT5: gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT45; blockBytes = 16; m_HasAlpha = true;  break;
        default: return false;
        }
    }
    else if ((hdr.ddspf.flags & kDDPF_RGB) && (hdr.ddspf.rgbBitCount == 32 || hdr.ddspf.rgbBitCount == 24))
    {
        bppBytes = hdr.ddspf.rgbBitCount / 8;
        m_HasAlpha = (hdr.ddspf.rgbBitCount == 32);
        swapBR = (hdr.ddspf.bMask == 0x000000FFu);
    }
    else
    {
        return false;
    }

    // PlayStation 3 249 MB GDDR3 VRAM policy:
    // - Terrain macro maps keep full native 2048x2048!
    // - Weapons, sky, UI & world textures keep crisp 1024px (stepping down gently only past 110 MB VRAM)
    const std::string normName = NormalizeTexName(m_Name.c_str());
    const bool isTerrain = (normName.rfind("terrain\\", 0) == 0);
    const bool isUI = !allowDownscale;
    const bool isWeaponTex = (normName.rfind("wpn\\", 0) == 0);
    const bool isActorOrSky = (normName.rfind("sky\\", 0) == 0 || normName.rfind("act\\", 0) == 0);
    u32 maxDim = allowDownscale ? u32(std::clamp(g_ps3_tex_max_dim, 128, 1024)) : 1024u;
    if (isTerrain)
    {
        maxDim = 2048u;
    }
    else if (allowDownscale)
    {
        const size_t usedTex = GetResourceManager().GetTotalBytesApprox();
        const u32 freeVram = GetDevice().GetFreeVramBytes();
        // Keep terrain at crisp 2048px and first-person weapons at 512px; keep NPCs/sky at 256px
        // and world props compact (128px past 4 MB) so PS3 retains ~45+ MB combined RAM+VRAM headroom
        // for ALife Zone-wide respawns, movement animations, and RmlUi Inventory/PDA.
        if (isWeaponTex)
            maxDim = std::min(maxDim, 512u);
        else if (isActorOrSky)
            maxDim = std::min(maxDim, 256u);
        else
            maxDim = std::min(maxDim, 256u);

        if (!isWeaponTex && !isActorOrSky && (usedTex >= (4u << 20) || freeVram < (64u << 20)))
            maxDim = std::min(maxDim, 128u);
        else if (isActorOrSky && (usedTex >= (18u << 20) || freeVram < (28u << 20)))
            maxDim = std::min(maxDim, 128u);
    }

    u32 w = hdr.width;
    u32 h = hdr.height;
    u32 skipMips = 0;
    while (skipMips + 1 < mipCount && (w > maxDim || h > maxDim) && w >= 8 && h >= 8)
    {
        const size_t mipSz = CalcMipSize(w, h, blockBytes, bppBytes);
        if (R->elapsed() <= int(mipSz))
            break;
        R->advance(int(mipSz));
        w = std::max(4u, w >> 1);
        h = std::max(4u, h >> 1);
        ++skipMips;
    }

    const size_t mip0Sz = CalcMipSize(w, h, blockBytes, bppBytes);
    if (R->elapsed() < int(mip0Sz))
        return false;

    if (gcmDxtFmt != 0)
    {
        const u32 remMips = (mipCount > skipMips) ? (mipCount - skipMips) : 1u;
        // Skip mipmaps on UI textures (1:1 sharp) and small <=128px props (~33% extra VRAM saved)
        const u32 wantMips = (isUI || (!isTerrain && w <= 128u && h <= 128u)) ? 1u : remMips;
        if (!UploadDXTToRSX(m_Tex, static_cast<const u8*>(R->pointer()), size_t(R->elapsed()),
                            w, h, gcmDxtFmt, blockBytes, wantMips, isUI))
            return false;
    }
    else
    {
        u32 dw = w, dh = h, step = 1;
        while ((dw > maxDim || dh > maxDim) && dw >= 16 && dh >= 16)
        {
            dw >>= 1;
            dh >>= 1;
            step <<= 1;
        }
        xr_vector<u8> rgba(size_t(dw) * size_t(dh) * 4u);
        const u8* src = static_cast<const u8*>(R->pointer());
        for (u32 y = 0; y < dh; ++y)
        {
            const u32 sy = y * step;
            for (u32 x = 0; x < dw; ++x)
            {
                const size_t si = (size_t(sy) * size_t(w) + size_t(x * step)) * bppBytes;
                const size_t di = (size_t(y) * size_t(dw) + size_t(x)) * 4u;
                const u8 c0 = src[si + 0];
                const u8 c1 = src[si + 1];
                const u8 c2 = src[si + 2];
                const u8 c3 = (bppBytes == 4) ? src[si + 3] : 255u;
                rgba[di + 0] = swapBR ? c2 : c0;
                rgba[di + 1] = c1;
                rgba[di + 2] = swapBR ? c0 : c2;
                rgba[di + 3] = c3;
            }
        }
        if (!UploadLinearARGB(m_Tex, rgba.data(), dw, dh, isUI))
            return false;
    }

    m_MemBytes.store(m_Tex.memBytes, std::memory_order_relaxed);
    if (isTerrain)
    {
        fprintf(stderr, "[ogsr/ps3] terrain tex '%s': %ux%u mips=%u (%u KB VRAM)\n",
                normName.c_str(), m_Tex.width, m_Tex.height, m_Tex.mipCount, (unsigned)(m_Tex.memBytes >> 10));
        fflush(stderr);
    }
    return true;
}

bool CRsxTexture::UploadPending()
{
    if (!m_PendingUpload.exchange(false, std::memory_order_acq_rel))
        return false;
    if (m_PendingFile.empty() || !IsRenderThread())
        return false;
    xr_ps3_vram_spill_pause(1);
    IReader* R = FS.r_open(m_PendingFile.c_str());
    if (!R)
    {
        xr_ps3_vram_spill_pause(0);
        return false;
    }
    const bool ok = LoadDDS(R, m_PendingDownscale);
    if (ok)
        m_LoadedName = m_PendingFile;
    FS.r_close(R);
    xr_ps3_vram_spill_pause(0);
    m_PendingFile.clear();
    return ok;
}

void CRsxTexture::Load(const char* Name)
{
    Unload();
    if (!Name || !Name[0])
        return;

    m_Name = Name;
    std::string norm = NormalizeTexName(Name);
    if (norm.empty())
        return;

    const bool isUI = (norm.rfind("ui\\", 0) == 0) || (norm.rfind("intro\\", 0) == 0);

    string_path fn{};
    if (!FS.exist(fn, "$game_textures$", norm.c_str(), ".dds"))
    {
        string_path seqFn{};
        if (FS.exist(seqFn, "$game_textures$", norm.c_str(), ".seq"))
        {
            if (IReader* S = FS.r_open(seqFn))
            {
                string256 line{};
                while (!S->eof())
                {
                    S->r_string(line, sizeof(line));
                    char* p = line;
                    while (*p == ' ' || *p == '\t') ++p;
                    if (!*p || (*p >= '0' && *p <= '9')) continue;
                    std::string first = NormalizeTexName(p);
                    if (!first.empty() && FS.exist(fn, "$game_textures$", first.c_str(), ".dds"))
                        break;
                }
                FS.r_close(S);
            }
        }
        if (!fn[0] && (norm.find("ui_mm_main_back") != std::string::npos || FS.exist(seqFn, "$game_textures$", norm.c_str(), ".ogm")))
        {
            if (!FS.exist(fn, "$game_textures$", "intro\\intro_l01_escape", ".dds"))
                if (!FS.exist(fn, "$game_textures$", "ui\\ui_mainmenu", ".dds"))
                    FS.exist(fn, "$game_textures$", "ui\\ui_load", ".dds");
        }
        if (!fn[0] && !FS.exist(fn, "$level$", norm.c_str(), ".dds"))
            return;
    }

    xr_ps3_vram_spill_pause(1);
    IReader* R = FS.r_open(fn);
    if (!R)
    {
        xr_ps3_vram_spill_pause(0);
        return;
    }

    // Defer VRAM allocation to main RSX thread if called from a worker thread
    if (!IsRenderThread())
    {
        if (R->length() >= 128 && R->r_u32() == kDDSMagic)
        {
            DDSHeader hdr{};
            if (ReadDDSHeaderLE(R, hdr))
            {
                m_OrigWidth = hdr.width;
                m_OrigHeight = hdr.height;
                m_PendingFile = fn;
                m_PendingDownscale = !isUI;
                m_PendingUpload.store(true, std::memory_order_release);
            }
        }
        FS.r_close(R);
        xr_ps3_vram_spill_pause(0);
        return;
    }

    if (LoadDDS(R, !isUI))
        m_LoadedName = fn;
    FS.r_close(R);
    xr_ps3_vram_spill_pause(0);
}

void CRsxSkyCube::Unload()
{
    for (int i = 0; i < 6; ++i)
    {
        if (faces[i].vramPtr)
        {
            GetDevice().DeferFreeVram(faces[i].vramPtr, faces[i].memBytes);
            faces[i] = {};
        }
    }
    memBytes = 0;
    valid = false;
}

CRsxTexture* CRsxResourceManager::GetOrLoad(const char* name, bool /*isUI*/)
{
    if (!name || !name[0])
        return nullptr;

    std::string key = NormalizeTexName(name);
    if (key.empty())
        return nullptr;

    {
        std::lock_guard<std::mutex> lk(m_Mx);
        auto it = m_Cache.find(key);
        if (it != m_Cache.end())
            return it->second;
    }

    auto* tex = xr_new<CRsxTexture>();
    tex->Load(name);

    std::lock_guard<std::mutex> lk(m_Mx);
    auto [it, inserted] = m_Cache.emplace(key, tex);
    if (!inserted)
    {
        xr_delete(tex);
        return it->second;
    }
    if (tex->GetHandle() != nullptr)
        m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    else
        EnqueuePendingUpload(tex);
    return tex;
}

void CRsxResourceManager::EnqueuePendingUpload(CRsxTexture* tex)
{
    if (!tex) return;
    std::lock_guard<std::mutex> lk(m_PendingMx);
    m_PendingUploads.push_back(tex);
}

void CRsxResourceManager::FlushPendingUploads()
{
    if (!IsRenderThread() || !IsInitialized())
        return;

    xr_vector<CRsxTexture*> toUp;
    {
        std::lock_guard<std::mutex> lk(m_PendingMx);
        if (m_PendingUploads.empty())
            return;
        toUp.swap(m_PendingUploads);
    }

    for (CRsxTexture* tex : toUp)
    {
        if (tex && tex->UploadPending())
            m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    }
}

CRsxTexture* CRsxResourceManager::GetTerrainDetailTexture()
{
    if (m_TerrainDetailTried || !IsRenderThread())
        return m_TerrainDetailTex;
    m_TerrainDetailTried = true;

    static const char* const kCandidates[] = {
        "detail\\detail_grnd_grass",
        "detail\\detail_grnd_earth",
        "detail\\detail_grnd_yantar",
        "detail\\detail_grnd_asphalt",
    };

    xr_vector<u8> rgba;
    u32 w = 0, h = 0;
    const char* picked = nullptr;
    for (const char* cand : kCandidates)
    {
        if (DecodeDDSLevelToRGBA(cand, 256u, rgba, w, h) && w >= 32 && h >= 32)
        {
            picked = cand;
            break;
        }
    }

    if (!picked)
    {
        w = h = 128u;
        rgba.resize(size_t(w) * size_t(h) * 4u);
        u32 rng = 0x51A1C0DEu;
        for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const u8 g = u8(116u + ((rng >> 24) & 31u)); // centered around 0.50 for *2 shader blend!
            rgba[i * 4 + 0] = g;
            rgba[i * 4 + 1] = g;
            rgba[i * 4 + 2] = g;
            rgba[i * 4 + 3] = 255u;
        }
        picked = "procedural";
    }
    else
    {
        // High-pass normalize around 0.50 luminance so `t1 * 2.0` in world.fcg adds crisp grass/soil grain!
        double sum = 0.0;
        const size_t n = size_t(w) * size_t(h);
        for (size_t i = 0; i < n; ++i)
            sum += (0.299 * rgba[i * 4 + 0] + 0.587 * rgba[i * 4 + 1] + 0.114 * rgba[i * 4 + 2]);
        const float mean = (n > 0) ? float(sum / double(n)) : 128.f;
        for (size_t i = 0; i < n; ++i)
        {
            for (int c = 0; c < 3; ++c)
            {
                const float d = (float(rgba[i * 4 + c]) - mean) * (1.f / 128.f);
                const float v = std::clamp(0.50f + d * 0.24f, 0.24f, 0.80f);
                rgba[i * 4 + c] = u8(v * 255.f);
            }
            rgba[i * 4 + 3] = 255u;
        }
    }

    auto* tex = xr_new<CRsxTexture>();
    tex->CreateFromRGBA(rgba.data(), w, h, false);
    m_TerrainDetailTex = tex;
    m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    fprintf(stderr, "[ogsr/ps3] terrain detail tex '%s': %ux%u (%u KB)\n",
            picked, w, h, (unsigned)(tex->GetMemBytes() >> 10));
    fflush(stderr);
    return m_TerrainDetailTex;
}

CRsxTexture* CRsxResourceManager::GetOrLoadLightmap(const char* lmap1, const char* lmap2)
{
    const std::string k1 = NormalizeTexName(lmap1);
    const std::string k2 = NormalizeTexName(lmap2);
    if (k1.empty() && k2.empty())
        return nullptr;
    const std::string key = k1 + "|" + k2;

    {
        std::lock_guard<std::mutex> lk(m_Mx);
        auto it = m_LmapCache.find(key);
        if (it != m_LmapCache.end())
            return it->second;
    }

    // PS3 GDDR3 budget: 128x128 baked radiosity lightmaps save ~5.6 MB VRAM with identical smooth lighting
    xr_vector<u8> d1, d2;
    u32 w1 = 0, h1 = 0, w2 = 0, h2 = 0;
    const bool ok1 = !k1.empty() && DecodeDDSLevelToRGBA(k1.c_str(), 128u, d1, w1, h1);
    const bool ok2 = !k2.empty() && DecodeDDSLevelToRGBA(k2.c_str(), 128u, d2, w2, h2);
    if (!ok1 && !ok2)
    {
        std::lock_guard<std::mutex> lk(m_Mx);
        m_LmapCache.emplace(key, nullptr);
        return nullptr;
    }

    const u32 W = ok2 ? w2 : w1;
    const u32 H = ok2 ? h2 : h1;
    xr_vector<u8> merged(size_t(W) * size_t(H) * 4u);
    const bool sameSize = ok1 && ok2 && w1 == w2 && h1 == h2;

    for (u32 y = 0; y < H; ++y)
    {
        for (u32 x = 0; x < W; ++x)
        {
            float r1 = 0.f, g1 = 0.f, b1 = 0.f;
            float r2 = 0.45f, g2 = 0.45f, b2 = 0.45f, sunVis = 0.35f;

            if (ok1)
            {
                const u32 x1 = sameSize ? x : (x * w1 / W);
                const u32 y1 = sameSize ? y : (y * h1 / H);
                const u8* p = &d1[(size_t(y1) * w1 + x1) * 4u];
                r1 = p[0] * (1.f / 255.f);
                g1 = p[1] * (1.f / 255.f);
                b1 = p[2] * (1.f / 255.f);
            }
            if (ok2)
            {
                const u8* p = &d2[(size_t(y) * w2 + x) * 4u];
                r2 = p[0] * (1.f / 255.f);
                g2 = p[1] * (1.f / 255.f);
                b2 = p[2] * (1.f / 255.f);
                sunVis = p[3] * (1.f / 255.f);
            }

            // Stored at 0.5x so `t1 * 2.0` in world.fcg unlocks real 0..2.0x overbright bunker lamps & sun!
            const float sunBoost = sunVis * 0.46f;
            const float lr = std::clamp((r1 * 1.30f + r2 * 0.74f + sunBoost + 0.24f) * 0.5f, 0.12f, 0.95f);
            const float lg = std::clamp((g1 * 1.26f + g2 * 0.74f + sunBoost * 0.96f + 0.24f) * 0.5f, 0.12f, 0.95f);
            const float lb = std::clamp((b1 * 1.18f + b2 * 0.78f + sunBoost * 0.88f + 0.25f) * 0.5f, 0.12f, 0.95f);

            u8* dst = &merged[(size_t(y) * W + x) * 4u];
            dst[0] = u8(lr * 255.f);
            dst[1] = u8(lg * 255.f);
            dst[2] = u8(lb * 255.f);
            dst[3] = 255u;
        }
    }

    auto* tex = xr_new<CRsxTexture>();
    tex->CreateFromRGBA(merged.data(), W, H, true);

    std::lock_guard<std::mutex> lk(m_Mx);
    auto [it, inserted] = m_LmapCache.emplace(key, tex);
    if (!inserted)
    {
        xr_delete(tex);
        return it->second;
    }
    m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    return tex;
}

CRsxSkyCube* CRsxResourceManager::GetOrLoadSkyCube(const char* skyName)
{
    std::string norm = NormalizeTexName(skyName);
    if (norm.empty())
        return nullptr;

    {
        std::lock_guard<std::mutex> lk(m_Mx);
        auto it = m_SkyCache.find(norm);
        if (it != m_SkyCache.end())
            return it->second;
    }

    auto* cube = xr_new<CRsxSkyCube>();
    string_path fn{};
    if (FS.exist(fn, "$game_textures$", norm.c_str(), ".dds"))
    {
        if (IReader* R = FS.r_open(fn))
        {
            if (R->length() >= 128 && R->r_u32() == kDDSMagic)
            {
                DDSHeader hdr{};
                if (ReadDDSHeaderLE(R, hdr) && (hdr.caps2 & kDDSCAPS2_CUBE))
                {
                    const u32 mipCount = hdr.mipMapCount > 0 ? hdr.mipMapCount : 1u;
                    u8 gcmDxtFmt = 0;
                    u32 blkBytes = 0, bppBytes = 0;
                    bool swapBR = false;
                    if (hdr.ddspf.flags & kDDPF_FOURCC)
                    {
                        if (hdr.ddspf.fourCC == kFourCC_DXT1)      { gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT1;  blkBytes = 8; }
                        else if (hdr.ddspf.fourCC == kFourCC_DXT3) { gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT23; blkBytes = 16; }
                        else if (hdr.ddspf.fourCC == kFourCC_DXT5) { gcmDxtFmt = GCM_TEXTURE_FORMAT_DXT45; blkBytes = 16; }
                    }
                    else if ((hdr.ddspf.flags & kDDPF_RGB) && (hdr.ddspf.rgbBitCount == 32 || hdr.ddspf.rgbBitCount == 24))
                    {
                        bppBytes = hdr.ddspf.rgbBitCount / 8;
                        swapBR = (hdr.ddspf.bMask == 0x000000FFu);
                    }

                    if ((gcmDxtFmt != 0 || bppBytes > 0) && EnsureInitialized())
                    {
                        constexpr u32 kSkyMaxDim = 256u;
                        bool allOk = true;
                        for (int f = 0; f < 6; ++f)
                        {
                            u32 w = hdr.width, h = hdr.height;
                            bool uploaded = false;
                            for (u32 m = 0; m < mipCount; ++m)
                            {
                                const size_t mSz = CalcMipSize(w, h, blkBytes, bppBytes);
                                if (R->elapsed() < int(mSz)) { allOk = false; break; }
                                if (!uploaded && ((w <= kSkyMaxDim && h <= kSkyMaxDim) || m + 1 == mipCount))
                                {
                                    if (gcmDxtFmt != 0)
                                    {
                                        uploaded = UploadDXTToRSX(cube->faces[f], static_cast<const u8*>(R->pointer()), mSz,
                                                                  w, h, gcmDxtFmt, blkBytes, 1, true);
                                    }
                                    else
                                    {
                                        xr_vector<u8> rgba(size_t(w) * size_t(h) * 4u);
                                        const u8* src = static_cast<const u8*>(R->pointer());
                                        for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i)
                                        {
                                            const u8 c0 = src[i * bppBytes + 0];
                                            const u8 c1 = src[i * bppBytes + 1];
                                            const u8 c2 = src[i * bppBytes + 2];
                                            rgba[i * 4 + 0] = swapBR ? c2 : c0;
                                            rgba[i * 4 + 1] = c1;
                                            rgba[i * 4 + 2] = swapBR ? c0 : c2;
                                            rgba[i * 4 + 3] = 255u;
                                        }
                                        uploaded = UploadLinearARGB(cube->faces[f], rgba.data(), w, h, true);
                                    }
                                    if (uploaded)
                                        cube->memBytes += cube->faces[f].memBytes;
                                }
                                R->advance(int(mSz));
                                w = std::max(1u, w >> 1);
                                h = std::max(1u, h >> 1);
                            }
                            if (!uploaded) allOk = false;
                        }
                        cube->valid = allOk;
                        if (allOk)
                            Msg("* [RSX] loaded skybox '%s' (%u KB VRAM)", norm.c_str(), (u32)(cube->memBytes >> 10));
                    }
                }
            }
            FS.r_close(R);
        }
    }

    std::lock_guard<std::mutex> lk(m_Mx);
    auto [it, inserted] = m_SkyCache.emplace(norm, cube);
    if (!inserted)
    {
        xr_delete(cube);
        return it->second;
    }
    m_TotalBytes.fetch_add(cube->memBytes, std::memory_order_relaxed);
    return cube;
}

void CRsxResourceManager::ClearLevelResources()
{
    std::lock_guard<std::mutex> lk(m_Mx);
    for (auto& kv : m_LmapCache)
    {
        if (kv.second)
        {
            m_TotalBytes.fetch_sub(std::min(m_TotalBytes.load(), kv.second->GetMemBytes()), std::memory_order_relaxed);
            xr_delete(kv.second);
        }
    }
    m_LmapCache.clear();
    for (auto& kv : m_SkyCache)
    {
        if (kv.second)
        {
            m_TotalBytes.fetch_sub(std::min(m_TotalBytes.load(), kv.second->memBytes), std::memory_order_relaxed);
            xr_delete(kv.second);
        }
    }
    m_SkyCache.clear();
}

void CRsxResourceManager::ClearAll()
{
    ClearLevelResources();
    {
        std::lock_guard<std::mutex> lk(m_PendingMx);
        m_PendingUploads.clear();
    }
    if (m_TerrainDetailTex)
    {
        xr_delete(m_TerrainDetailTex);
        m_TerrainDetailTex = nullptr;
    }
    m_TerrainDetailTried = false;
    std::lock_guard<std::mutex> lk(m_Mx);
    for (auto& kv : m_Cache)
        xr_delete(kv.second);
    m_Cache.clear();
    m_TotalBytes.store(0, std::memory_order_relaxed);
    if (m_WhiteTex.vramPtr)
    {
        GetDevice().DeferFreeVram(m_WhiteTex.vramPtr, m_WhiteTex.memBytes);
        m_WhiteTex = {};
    }
}

void CRsxResourceManager::GetMemoryUsage(u32& totalBytes, u32& count) const
{
    std::lock_guard<std::mutex> lk(m_Mx);
    size_t sum = 0;
    for (const auto& kv : m_Cache)
        if (kv.second) sum += kv.second->GetMemBytes();
    for (const auto& kv : m_LmapCache)
        if (kv.second) sum += kv.second->GetMemBytes();
    for (const auto& kv : m_SkyCache)
        if (kv.second) sum += kv.second->memBytes;
    totalBytes = static_cast<u32>(sum);
    count = static_cast<u32>(m_Cache.size() + m_LmapCache.size() + m_SkyCache.size());
}

const RsxTexHandle* CRsxResourceManager::GetWhiteTexture()
{
    if (!m_WhiteTex.valid && EnsureInitialized())
    {
        static const u8 kWhite[16] = {
            255,255,255,255, 255,255,255,255,
            255,255,255,255, 255,255,255,255
        };
        UploadLinearARGB(m_WhiteTex, kWhite, 2, 2, true);
    }
    return &m_WhiteTex;
}

xr_vector<ITexture*> CRsxResourceManager::FindTexture(const char* Name) const
{
    xr_vector<ITexture*> out;
    if (!Name || !Name[0])
        return out;
    const std::string key = NormalizeTexName(Name);
    std::lock_guard<std::mutex> lk(m_Mx);
    auto it = m_Cache.find(key);
    if (it != m_Cache.end() && it->second)
        out.push_back(it->second);
    return out;
}

CRsxResourceManager& GetResourceManager()
{
    static CRsxResourceManager s_mgr;
    return s_mgr;
}

} // namespace RsxRender
