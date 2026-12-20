// PS Vita vitaGL Texture Loader — hardware S3TC DXT1/DXT3/DXT5 + potato mipmap skipping.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_texture.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace VitaGL
{

namespace
{

constexpr u32 kDDSMagic = 0x20534444u; // "DDS "
constexpr u32 kFourCC_DXT1 = 0x31545844u;
constexpr u32 kFourCC_DXT3 = 0x33545844u;
constexpr u32 kFourCC_DXT5 = 0x35545844u;
constexpr u32 kDDPF_FOURCC = 0x00000004u;
constexpr u32 kDDPF_RGB    = 0x00000040u;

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

} // namespace

CVitaTexture::~CVitaTexture()
{
    Unload();
}

void CVitaTexture::Unload()
{
    if (m_TexId)
    {
        if (IsInitialized())
            glDeleteTextures(1, &m_TexId);
        m_TexId = 0;
    }
    m_MemBytes = 0;
}

void CVitaTexture::CreateFromRGBA(const void* rgba, u32 w, u32 h)
{
    Unload();
    if (!rgba || w == 0 || h == 0 || !EnsureInitialized())
        return;

    glGenTextures(1, &m_TexId);
    glBindTexture(GL_TEXTURE_2D, m_TexId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    m_OrigWidth = m_GpuWidth = w;
    m_OrigHeight = m_GpuHeight = h;
    m_HasAlpha = true;
    m_MemBytes = size_t(w) * size_t(h) * 4u;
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

    // Potato mode VRAM/RAM saver: skip top mipmaps on world textures so everything fits in Vita CDRAM!
    const u32 maxDim = allowPotatoDownscale ? u32(std::clamp(g_vita_tex_max_dim, 32, 1024)) : 1024u;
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

    glGenTextures(1, &m_TexId);
    glBindTexture(GL_TEXTURE_2D, m_TexId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    if (compressedFmt != 0)
    {
        // Zero-copy upload straight to Vita SGX543 hardware S3TC unit in CDRAM VRAM!
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, compressedFmt, (GLsizei)w, (GLsizei)h, 0, (GLsizei)dataSz, R->pointer());
        m_MemBytes = dataSz;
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
            const u8 c3 = (bppBytes == 4) ? src[i * bppBytes + 3] : 255u;
            rgba[i * 4 + 0] = swapBR ? c2 : c0;
            rgba[i * 4 + 1] = c1;
            rgba[i * 4 + 2] = swapBR ? c0 : c2;
            rgba[i * 4 + 3] = c3;
        }
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        m_MemBytes = rgba.size();
    }

    m_GpuWidth = w;
    m_GpuHeight = h;
    return true;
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

    // UI textures keep higher resolution so text/HUD stays legible on Vita's 960x544 OLED.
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
                    if (!*p || (*p >= '0' && *p <= '9')) continue; // skip FPS number line
                    std::string first = NormalizeTexName(p);
                    if (!first.empty() && FS.exist(fn, "$game_textures$", first.c_str(), ".dds"))
                        break;
                }
                FS.r_close(S);
            }
        }
        // Static backdrop fallback for .ogm main menu videos (saves CPU/RAM on Vita)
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

    if (LoadDDS(R, !isUI))
        m_LoadedName = fn;
    FS.r_close(R);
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
    return tex;
}

void CVitaResourceManager::ClearAll()
{
    std::lock_guard<std::mutex> lk(m_Mx);
    for (auto& kv : m_Cache)
        xr_delete(kv.second);
    m_Cache.clear();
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
    totalBytes = static_cast<u32>(sum);
    count = static_cast<u32>(m_Cache.size());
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
