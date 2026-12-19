#pragma once
// PS Vita vitaGL Texture Manager with automatic potato DDS mipmap skipping
// and hardware S3TC (DXT1/DXT3/DXT5) upload directly into Vita CDRAM VRAM.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_gl_common.h"
#include "../../xr_3da/Render.h"

#include <string>
#include <unordered_map>
#include <mutex>

namespace VitaGL
{

class CVitaTexture final : public ITexture
{
public:
    CVitaTexture() = default;
    ~CVitaTexture() override;

    const char* GetName() const override { return m_Name.c_str(); }
    const char* GetLoadedName() const override { return m_LoadedName.c_str(); }

    void Load(const char* Name) override;
    void Unload() override;

    u32 get_Width() override { return m_OrigWidth ? m_OrigWidth : 1; }
    u32 get_Height() override { return m_OrigHeight ? m_OrigHeight : 1; }

    GLuint GetGLId() const { return m_TexId; }
    bool   HasAlpha() const { return m_HasAlpha; }
    size_t GetMemBytes() const { return m_MemBytes; }

    void CreateFromRGBA(const void* rgba, u32 w, u32 h);

private:
    bool LoadDDS(IReader* R, bool allowPotatoDownscale);

    std::string m_Name;
    std::string m_LoadedName;
    GLuint      m_TexId      = 0;
    u32         m_OrigWidth  = 0;
    u32         m_OrigHeight = 0;
    u32         m_GpuWidth   = 0;
    u32         m_GpuHeight  = 0;
    size_t      m_MemBytes   = 0;
    bool        m_HasAlpha   = false;
};

class CVitaResourceManager final : public IResourceManager
{
public:
    CVitaResourceManager() = default;
    ~CVitaResourceManager() override { ClearAll(); }

    CVitaTexture* GetOrLoad(const char* name, bool isUI = false);
    void          ClearAll();
    void          GetMemoryUsage(u32& totalBytes, u32& count) const;
    GLuint        GetWhiteTexture();

    xr_vector<ITexture*> FindTexture(const char* Name) const override;

private:
    mutable std::mutex                             m_Mx;
    std::unordered_map<std::string, CVitaTexture*> m_Cache;
    GLuint                                         m_WhiteTex = 0;
};

CVitaResourceManager& GetResourceManager();

} // namespace VitaGL
