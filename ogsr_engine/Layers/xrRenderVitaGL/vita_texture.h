#pragma once
// PS Vita vitaGL Texture Manager: hardware S3TC (DXT1/DXT3/DXT5) full mipmap chains,
// trilinear + anisotropic filtering, VRAM budget guard, combined X-Ray lightmaps,
// and DDS cubemap skybox face loader.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_gl_common.h"
#include "../../xr_3da/Render.h"

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>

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
    bool UploadPending();

    u32 get_Width() override { return m_OrigWidth ? m_OrigWidth : 1; }
    u32 get_Height() override { return m_OrigHeight ? m_OrigHeight : 1; }

    GLuint GetGLId() const { return m_TexId.load(std::memory_order_acquire); }
    bool   HasAlpha() const { return m_HasAlpha; }
    size_t GetMemBytes() const { return m_MemBytes.load(std::memory_order_relaxed); }

    void CreateFromRGBA(const void* rgba, u32 w, u32 h, bool clamp = true);

private:
    bool LoadDDS(IReader* R, bool allowPotatoDownscale);

    std::string         m_Name;
    std::string         m_LoadedName;
    std::string         m_PendingFile;
    std::atomic<GLuint> m_TexId{0};
    u32                 m_OrigWidth  = 0;
    u32                 m_OrigHeight = 0;
    u32                 m_GpuWidth   = 0;
    u32                 m_GpuHeight  = 0;
    std::atomic<size_t> m_MemBytes{0};
    bool                m_HasAlpha         = false;
    bool                m_PendingDownscale = true;
    std::atomic<bool>   m_PendingUpload{false};
};

struct CVitaSkyCube
{
    // 6 separate 2D face textures: 0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z
    GLuint faces[6] = {0, 0, 0, 0, 0, 0};
    size_t memBytes = 0;
    bool   valid    = false;

    void Unload();
    ~CVitaSkyCube() { Unload(); }
};

class CVitaResourceManager final : public IResourceManager
{
public:
    CVitaResourceManager() = default;
    ~CVitaResourceManager() override { ClearAll(); }

    CVitaTexture* GetOrLoad(const char* name, bool isUI = false);
    CVitaTexture* GetOrLoadLightmap(const char* lmap1, const char* lmap2);
    CVitaSkyCube* GetOrLoadSkyCube(const char* skyName);
    CVitaTexture* GetTerrainDetailTexture();
    void          EnqueuePendingUpload(CVitaTexture* tex);
    void          EnqueueDeferredDelete(GLuint texId);
    void          FlushPendingUploads();
    void          ClearLevelResources();
    void          ClearAll();
    void          GetMemoryUsage(u32& totalBytes, u32& count) const;
    size_t        GetTotalBytesApprox() const { return m_TotalBytes.load(std::memory_order_relaxed); }
    GLuint        GetWhiteTexture();

    xr_vector<ITexture*> FindTexture(const char* Name) const override;

private:
    mutable std::mutex                             m_Mx;
    std::unordered_map<std::string, CVitaTexture*> m_Cache;
    std::unordered_map<std::string, CVitaTexture*> m_LmapCache;
    std::unordered_map<std::string, CVitaSkyCube*> m_SkyCache;
    std::mutex                                     m_PendingMx;
    xr_vector<CVitaTexture*>                       m_PendingUploads;
    xr_vector<GLuint>                              m_DeferredDelTex;
    std::atomic<size_t>                            m_TotalBytes{0};
    GLuint                                         m_WhiteTex = 0;
    CVitaTexture*                                  m_TerrainDetailTex = nullptr;
    bool                                           m_TerrainDetailTried = false;
};

CVitaResourceManager& GetResourceManager();

} // namespace VitaGL
