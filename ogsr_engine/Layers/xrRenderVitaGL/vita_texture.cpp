// PS Vita vitaGL Texture Manager: full hardware S3TC mipchains + trilinear/AF,
// combined X-Ray baked lightmaps (lmap#N_1 + lmap#N_2) & DDS cubemap skyboxes.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_texture.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace VitaGL
{

namespace
{

constexpr u32 kDDSMagic      = 0x20534444u; // "DDS "
constexpr u32 kFourCC_DXT1   = 0x31545844u;
constexpr u32 kFourCC_DXT3   = 0x33545844u;
constexpr u32 kFourCC_DXT5   = 0x35545844u;
constexpr u32 kDDPF_FOURCC   = 0x00000004u;
constexpr u32 kDDPF_RGB      = 0x00000040u;
constexpr u32 kDDSCAPS2_CUBE = 0x00000200u;

// Keep CDRAM texture footprint safely under ~72 MB (out of 96 MB CDRAM VRAM)
constexpr size_t kVitaVramSoftCap = 68u << 20;

#pragma pack(push, 1)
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
#pragma pack(pop)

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

// Compact DXT1 / DXT3 / DXT5 software decoder used ONLY for ~8 small 256x256 level lightmaps at level_Load!
bool DecodeDDSLevelToRGBA(const char* lmapName, u32 maxDim, xr_vector<u8>& outRgba, u32& outW, u32& outH)
{
    if (!lmapName || !lmapName[0])
        return false;
    string_path fn{};
    if (!FS.exist(fn, "$level$", lmapName, ".dds") && !FS.exist(fn, "$game_textures$", lmapName, ".dds"))
        return false;

    IReader* R = FS.r_open(fn);
    if (!R || R->length() < int(4 + sizeof(DDSHeader)))
    {
        if (R) FS.r_close(R);
        return false;
    }

    const u32 magic = R->r_u32();
    DDSHeader hdr{};
    R->r(&hdr, sizeof(hdr));
    if (magic != kDDSMagic || hdr.size != 124 || hdr.width == 0 || hdr.height == 0)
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

CVitaTexture::~CVitaTexture()
{
    Unload();
}

void CVitaTexture::Unload()
{
    m_PendingUpload.store(false, std::memory_order_release);
    const GLuint id = m_TexId.exchange(0u, std::memory_order_acq_rel);
    if (id)
    {
        if (IsInitialized())
        {
            if (IsGLThread())
                glDeleteTextures(1, &id);
            else
                GetResourceManager().EnqueueDeferredDelete(id);
        }
    }
    m_MemBytes.store(0u, std::memory_order_relaxed);
}

void CVitaTexture::CreateFromRGBA(const void* rgba, u32 w, u32 h, bool clamp)
{
    Unload();
    if (!rgba || w == 0 || h == 0 || !EnsureInitialized())
        return;

    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    m_OrigWidth = m_GpuWidth = w;
    m_OrigHeight = m_GpuHeight = h;
    m_HasAlpha = true;
    m_MemBytes.store(size_t(w) * size_t(h) * 4u, std::memory_order_relaxed);
    m_TexId.store(id, std::memory_order_release);
}

bool CVitaTexture::LoadDDS(IReader* R, bool allowPotatoDownscale)
{
    if (!R || R->length() < int(4 + sizeof(DDSHeader)))
        return false;

    const u32 magic = R->r_u32();
    if (magic != kDDSMagic)
        return false;

    DDSHeader hdr{};
    R->r(&hdr, sizeof(hdr));
    if (hdr.size != 124 || hdr.width == 0 || hdr.height == 0)
        return false;

    const u32 mipCount = hdr.mipMapCount > 0 ? hdr.mipMapCount : 1u;
    m_OrigWidth = hdr.width;
    m_OrigHeight = hdr.height;

    GLenum compressedFmt = 0;
    u32 blockBytes = 0;
    u32 bppBytes = 0;
    bool swapBR = false;

    if (hdr.ddspf.flags & kDDPF_FOURCC)
    {
        switch (hdr.ddspf.fourCC)
        {
        case kFourCC_DXT1:
            compressedFmt = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
            blockBytes = 8;
            m_HasAlpha = false;
            break;
        case kFourCC_DXT3:
            compressedFmt = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
            blockBytes = 16;
            m_HasAlpha = true;
            break;
        case kFourCC_DXT5:
            compressedFmt = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
            blockBytes = 16;
            m_HasAlpha = true;
            break;
        default:
            return false; // unsupported FourCC on SGX543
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

    // Balanced PS Vita VRAM policy:
    // - Terrain macro maps (terrain\*) NEVER get crushed to 128px/256px! Keep full native 1024-2048px
    //   (1024x1024 DXT1 is only 512 KB, 2048x2048 DXT1 is 2 MB — huge sharpness gain at ZERO FPS cost!).
    // - First-person weapons & sky keep crisp 512px.
    // - World/prop/NPC textures step 256px -> 128px -> 64px so total TEX stays ~22-26 MB inside 92 MB CDRAM
    //   (with 50 MB level VB+IB, leaving 16+ MB free CDRAM headroom when exploring outdoors!).
    const std::string normName = NormalizeTexName(m_Name.c_str());
    const bool isTerrain = (normName.rfind("terrain\\", 0) == 0);
    const bool isWpnOrSky = (normName.rfind("wpn\\", 0) == 0) || (normName.rfind("sky\\", 0) == 0);
    u32 maxDim = allowPotatoDownscale ? u32(std::clamp(g_vita_tex_max_dim, 32, 1024)) : 1024u;
    if (isTerrain)
    {
        maxDim = 2048u;
    }
    else if (allowPotatoDownscale)
    {
        const size_t usedTex = GetResourceManager().GetTotalBytesApprox();
        if (isWpnOrSky)
        {
            if (usedTex >= (26u << 20))
                maxDim = std::min(maxDim, 256u);
        }
        else
        {
            maxDim = std::min(maxDim, 256u);
            if (usedTex >= (24u << 20))
                maxDim = std::min(maxDim, 64u);
            else if (usedTex >= (10u << 20))
                maxDim = std::min(maxDim, 128u);
        }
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

    const size_t dataSz = CalcMipSize(w, h, blockBytes, bppBytes);
    if (R->elapsed() < int(dataSz))
        return false;

    if (!EnsureInitialized())
        return false;

    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    size_t totalMem = 0;
    if (compressedFmt != 0)
    {
        // Zero-copy upload of crisp S3TC mip-0 straight into Vita CDRAM VRAM!
        // (vitaGL allocates single-level SceGxmTexture on glCompressedTexImage2D level 0; level > 0 crashes!)
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, compressedFmt, (GLsizei)w, (GLsizei)h, 0, (GLsizei)dataSz, R->pointer());
        totalMem = dataSz;
    }
    else
    {
        u32 dw = w, dh = h;
        u32 step = 1;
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
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)dw, (GLsizei)dh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        w = dw;
        h = dh;
        totalMem = rgba.size();
    }

    m_GpuWidth = w;
    m_GpuHeight = h;
    m_MemBytes.store(totalMem, std::memory_order_relaxed);
    m_TexId.store(id, std::memory_order_release);
    if (isTerrain)
    {
        fprintf(stderr, "[ogsr/vita] terrain tex '%s': %ux%u (orig %ux%u, %u KB)\n",
                normName.c_str(), w, h, m_OrigWidth, m_OrigHeight, (unsigned)(totalMem >> 10));
        fflush(stderr);
    }
    return true;
}

bool CVitaTexture::UploadPending()
{
    if (!m_PendingUpload.exchange(false, std::memory_order_acq_rel))
        return false;
    if (m_PendingFile.empty() || !IsGLThread())
        return false;
    IReader* R = FS.r_open(m_PendingFile.c_str());
    if (!R)
        return false;
    const bool ok = LoadDDS(R, m_PendingDownscale);
    if (ok)
        m_LoadedName = m_PendingFile;
    FS.r_close(R);
    m_PendingFile.clear();
    return ok;
}

void CVitaTexture::Load(const char* Name)
{
    Unload();
    if (!Name || !Name[0])
        return;

    m_Name = Name;
    std::string norm = NormalizeTexName(Name);
    if (norm.empty())
        return;

    // UI textures keep full resolution so text/HUD stays razor-sharp on Vita's 960x544 OLED.
    const bool isUI = (norm.rfind("ui\\", 0) == 0) || (norm.rfind("intro\\", 0) == 0);

    string_path fn{};
    if (!FS.exist(fn, "$game_textures$", norm.c_str(), ".dds"))
    {
        // Support X-Ray .seq animated texture lists (pick first valid frame .dds)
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
        // Static backdrop fallback for .ogm main menu videos
        if (!fn[0] && (norm.find("ui_mm_main_back") != std::string::npos || FS.exist(seqFn, "$game_textures$", norm.c_str(), ".ogm")))
        {
            if (!FS.exist(fn, "$game_textures$", "intro\\intro_l01_escape", ".dds"))
                if (!FS.exist(fn, "$game_textures$", "ui\\ui_mainmenu", ".dds"))
                    FS.exist(fn, "$game_textures$", "ui\\ui_load", ".dds");
        }
        if (!fn[0] && !FS.exist(fn, "$level$", norm.c_str(), ".dds"))
            return;
    }

    IReader* R = FS.r_open(fn);
    if (!R)
        return;

    // vitaGL is strictly single-threaded: when seqParallel worker threads spawn new NPCs/weapons outdoors,
    // NEVER invoke glGenTextures/glCompressedTexImage2D off the GL thread! Parse DDS header dimensions now
    // and defer the GPU upload to the main GL thread at the start of the next frame!
    if (!IsGLThread())
    {
        if (R->length() >= int(4 + sizeof(DDSHeader)) && R->r_u32() == kDDSMagic)
        {
            DDSHeader hdr{};
            R->r(&hdr, sizeof(hdr));
            if (hdr.size == 124 && hdr.width > 0 && hdr.height > 0)
            {
                m_OrigWidth = hdr.width;
                m_OrigHeight = hdr.height;
                m_PendingFile = fn;
                m_PendingDownscale = !isUI;
                m_PendingUpload.store(true, std::memory_order_release);
            }
        }
        FS.r_close(R);
        return;
    }

    if (LoadDDS(R, !isUI))
        m_LoadedName = fn;
    FS.r_close(R);
}

void CVitaSkyCube::Unload()
{
    if (IsInitialized())
    {
        for (int i = 0; i < 6; ++i)
        {
            if (faces[i])
            {
                glDeleteTextures(1, &faces[i]);
                faces[i] = 0;
            }
        }
    }
    memBytes = 0;
    valid = false;
}

CVitaTexture* CVitaResourceManager::GetOrLoad(const char* name, bool /*isUI*/)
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

    auto* tex = xr_new<CVitaTexture>();
    tex->Load(name);

    std::lock_guard<std::mutex> lk(m_Mx);
    auto [it, inserted] = m_Cache.emplace(key, tex);
    if (!inserted)
    {
        xr_delete(tex);
        return it->second;
    }
    if (tex->GetGLId() != 0)
        m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    else
        EnqueuePendingUpload(tex);
    return tex;
}

void CVitaResourceManager::EnqueuePendingUpload(CVitaTexture* tex)
{
    if (!tex)
        return;
    std::lock_guard<std::mutex> lk(m_PendingMx);
    m_PendingUploads.push_back(tex);
}

void CVitaResourceManager::EnqueueDeferredDelete(GLuint texId)
{
    if (!texId)
        return;
    std::lock_guard<std::mutex> lk(m_PendingMx);
    m_DeferredDelTex.push_back(texId);
}

void CVitaResourceManager::FlushPendingUploads()
{
    if (!IsGLThread() || !IsInitialized())
        return;

    xr_vector<GLuint> toDel;
    xr_vector<CVitaTexture*> toUp;
    {
        std::lock_guard<std::mutex> lk(m_PendingMx);
        if (m_DeferredDelTex.empty() && m_PendingUploads.empty())
            return;
        toDel.swap(m_DeferredDelTex);
        toUp.swap(m_PendingUploads);
    }

    if (!toDel.empty())
        glDeleteTextures((GLsizei)toDel.size(), toDel.data());

    for (CVitaTexture* tex : toUp)
    {
        if (tex && tex->UploadPending())
            m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    }
}

CVitaTexture* CVitaResourceManager::GetTerrainDetailTexture()
{
    if (m_TerrainDetailTried || !IsGLThread())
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
        // Procedural seamless soil/grass micro-grain fallback (128x128)
        w = h = 128u;
        rgba.resize(size_t(w) * size_t(h) * 4u);
        u32 rng = 0x51A1C0DEu;
        for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const u8 g = u8(190u + ((rng >> 24) & 63u));
            rgba[i * 4 + 0] = g;
            rgba[i * 4 + 1] = g;
            rgba[i * 4 + 2] = g;
            rgba[i * 4 + 3] = 255u;
        }
        picked = "procedural";
    }
    else
    {
        // High-pass normalize around ~0.90 luminance so standard GL_MODULATE adds crisp grass/pebble
        // micro-detail on GL_TEXTURE1 without darkening the terrain!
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
                const float v = std::clamp(0.92f + d * 0.34f, 0.52f, 1.0f);
                rgba[i * 4 + c] = u8(v * 255.f);
            }
            rgba[i * 4 + 3] = 255u;
        }
    }

    auto* tex = xr_new<CVitaTexture>();
    tex->CreateFromRGBA(rgba.data(), w, h, false); // GL_REPEAT for seamless world tiling!
    m_TerrainDetailTex = tex;
    m_TotalBytes.fetch_add(tex->GetMemBytes(), std::memory_order_relaxed);
    fprintf(stderr, "[ogsr/vita] terrain detail tex '%s': %ux%u (%u KB)\n",
            picked, w, h, (unsigned)(tex->GetMemBytes() >> 10));
    fflush(stderr);
    return m_TerrainDetailTex;
}

CVitaTexture* CVitaResourceManager::GetOrLoadLightmap(const char* lmap1, const char* lmap2)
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

    // Decode both lmap#N_1 (baked static lamps/bounce) & lmap#N_2 (hemi AO + sun shadow mask) at 128px
    // (64 KB each with smooth GPU GL_LINEAR filtering — 4x less VRAM than 256px, identical smooth gradients!)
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

            // Combine: warm baked bunker/indoor lamps (lmap1) + outdoor hemisphere AO (lmap2.rgb)
            // + baked sun shadow contrast (lmap2.a) + crisp moody floor (0.24).
            // Stored at full 1.0x brightness for rock-solid standard GL_MODULATE on GL_TEXTURE1!
            const float sunBoost = sunVis * 0.44f;
            const float lr = std::clamp(r1 * 1.28f + r2 * 0.74f + sunBoost + 0.24f, 0.24f, 1.0f);
            const float lg = std::clamp(g1 * 1.24f + g2 * 0.74f + sunBoost * 0.96f + 0.24f, 0.24f, 1.0f);
            const float lb = std::clamp(b1 * 1.15f + b2 * 0.78f + sunBoost * 0.88f + 0.25f, 0.24f, 1.0f);

            u8* dst = &merged[(size_t(y) * W + x) * 4u];
            dst[0] = u8(lr * 255.f);
            dst[1] = u8(lg * 255.f);
            dst[2] = u8(lb * 255.f);
            dst[3] = 255u;
        }
    }

    auto* tex = xr_new<CVitaTexture>();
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

CVitaSkyCube* CVitaResourceManager::GetOrLoadSkyCube(const char* skyName)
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

    auto* cube = xr_new<CVitaSkyCube>();
    string_path fn{};
    if (FS.exist(fn, "$game_textures$", norm.c_str(), ".dds"))
    {
        if (IReader* R = FS.r_open(fn))
        {
            if (R->length() >= int(4 + sizeof(DDSHeader)) && R->r_u32() == kDDSMagic)
            {
                DDSHeader hdr{};
                R->r(&hdr, sizeof(hdr));
                if (hdr.size == 124 && hdr.width > 0 && hdr.height > 0 && (hdr.caps2 & kDDSCAPS2_CUBE))
                {
                    const u32 mipCount = hdr.mipMapCount > 0 ? hdr.mipMapCount : 1u;
                    GLenum cFmt = 0;
                    u32 blkBytes = 0, bppBytes = 0;
                    bool swapBR = false;
                    if (hdr.ddspf.flags & kDDPF_FOURCC)
                    {
                        if (hdr.ddspf.fourCC == kFourCC_DXT1)      { cFmt = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT; blkBytes = 8; }
                        else if (hdr.ddspf.fourCC == kFourCC_DXT3) { cFmt = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT; blkBytes = 16; }
                        else if (hdr.ddspf.fourCC == kFourCC_DXT5) { cFmt = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT; blkBytes = 16; }
                    }
                    else if ((hdr.ddspf.flags & kDDPF_RGB) && (hdr.ddspf.rgbBitCount == 32 || hdr.ddspf.rgbBitCount == 24))
                    {
                        bppBytes = hdr.ddspf.rgbBitCount / 8;
                        swapBR = (hdr.ddspf.bMask == 0x000000FFu);
                    }

                    if ((cFmt != 0 || bppBytes > 0) && EnsureInitialized())
                    {
                        constexpr u32 kSkyMaxDim = 256u;
                        bool allOk = true;
                        for (int f = 0; f < 6; ++f)
                        {
                            u32 w = hdr.width, h = hdr.height;
                            u32 uploaded = 0;
                            for (u32 m = 0; m < mipCount; ++m)
                            {
                                const size_t mSz = CalcMipSize(w, h, blkBytes, bppBytes);
                                if (R->elapsed() < int(mSz)) { allOk = false; break; }
                                if (!uploaded && ((w <= kSkyMaxDim && h <= kSkyMaxDim) || m + 1 == mipCount))
                                {
                                    glGenTextures(1, &cube->faces[f]);
                                    glBindTexture(GL_TEXTURE_2D, cube->faces[f]);
                                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                                    if (cFmt != 0)
                                    {
                                        glCompressedTexImage2D(GL_TEXTURE_2D, 0, cFmt, (GLsizei)w, (GLsizei)h, 0, (GLsizei)mSz, R->pointer());
                                        cube->memBytes += mSz;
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
                                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                                        cube->memBytes += rgba.size();
                                    }
                                    uploaded = 1;
                                }
                                R->advance(int(mSz));
                                w = std::max(1u, w >> 1);
                                h = std::max(1u, h >> 1);
                            }
                            if (!uploaded) allOk = false;
                        }
                        cube->valid = allOk;
                        if (allOk)
                            Msg("* [VitaGL] loaded skybox '%s' (%u KB VRAM)", norm.c_str(), (u32)(cube->memBytes >> 10));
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

void CVitaResourceManager::ClearLevelResources()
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

void CVitaResourceManager::ClearAll()
{
    ClearLevelResources();
    {
        std::lock_guard<std::mutex> lk(m_PendingMx);
        m_PendingUploads.clear();
        if (!m_DeferredDelTex.empty() && IsInitialized() && IsGLThread())
            glDeleteTextures((GLsizei)m_DeferredDelTex.size(), m_DeferredDelTex.data());
        m_DeferredDelTex.clear();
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
    if (m_WhiteTex && IsInitialized())
    {
        glDeleteTextures(1, &m_WhiteTex);
        m_WhiteTex = 0;
    }
}

void CVitaResourceManager::GetMemoryUsage(u32& totalBytes, u32& count) const
{
    std::lock_guard<std::mutex> lk(m_Mx);
    size_t sum = 0;
    for (const auto& kv : m_Cache)
        if (kv.second)
            sum += kv.second->GetMemBytes();
    for (const auto& kv : m_LmapCache)
        if (kv.second)
            sum += kv.second->GetMemBytes();
    for (const auto& kv : m_SkyCache)
        if (kv.second)
            sum += kv.second->memBytes;
    totalBytes = static_cast<u32>(sum);
    count = static_cast<u32>(m_Cache.size() + m_LmapCache.size() + m_SkyCache.size());
}

GLuint CVitaResourceManager::GetWhiteTexture()
{
    if (!m_WhiteTex && EnsureInitialized())
    {
        const u32 white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        glGenTextures(1, &m_WhiteTex);
        glBindTexture(GL_TEXTURE_2D, m_WhiteTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    }
    return m_WhiteTex;
}

xr_vector<ITexture*> CVitaResourceManager::FindTexture(const char* Name) const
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

CVitaResourceManager& GetResourceManager()
{
    static CVitaResourceManager s_mgr;
    return s_mgr;
}

} // namespace VitaGL
