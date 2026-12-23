#pragma once
// PlayStation 3 RSX Texture Manager: native hardware S3TC (DXT1/DXT3/DXT5) mipchains,
// trilinear + anisotropic filtering, 148 MB GDDR3 VRAM budget, combined X-Ray lightmaps,
// crisp 2048x2048 terrain + micro-detail, and DDS cubemap skybox face loader.
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_common.h"
#include "rsx_device.h"
#include "../../xr_3da/Render.h"

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>

namespace RsxRender
{

class CRsxTexture final : public ITexture
{
public:
    CRsxTexture() = default;
    ~CRsxTexture() override;

    const char* GetName() const override { return m_Name.c_str(); }
    const char* GetLoadedName() const override { return m_LoadedName.c_str(); }

    void Load(const char* Name) override;
    void Unload() override;
    bool UploadPending();

    u32 get_Width() override { return m_OrigWidth ? m_OrigWidth : 1; }
    u32 get_Height() override { return m_OrigHeight ? m_OrigHeight : 1; }

    const RsxTexHandle* GetHandle() const { return m_Tex.valid ? &m_Tex : nullptr; }
    bool   HasAlpha() const { return m_HasAlpha; }
    size_t GetMemBytes() const { return m_MemBytes.load(std::memory_order_relaxed); }

    void CreateFromRGBA(const void* rgba, u32 w, u32 h, bool clamp = true);

private:
    bool LoadDDS(IReader* R, bool allowDownscale);

    std::string         m_Name;
    std::string         m_LoadedName;
    std::string         m_PendingFile;
    RsxTexHandle        m_Tex{};
    u32                 m_OrigWidth        = 0;
    u32                 m_OrigHeight       = 0;
    std::atomic<size_t> m_MemBytes{0};
    bool                m_HasAlpha         = false;
    bool                m_PendingDownscale = true;
    std::atomic<bool>   m_PendingUpload{false};
};

struct CRsxSkyCube
{
    // 6 separate 2D face textures: 0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z
    RsxTexHandle faces[6]{};
    size_t       memBytes = 0;
    bool         valid    = false;

    void Unload();
    ~CRsxSkyCube() { Unload(); }
};

class CRsxResourceManager final : public IResourceManager
{
public:
    CRsxResourceManager() = default;
    ~CRsxResourceManager() override { ClearAll(); }

    CRsxTexture*        GetOrLoad(const char* name, bool isUI = false);
    CRsxTexture*        GetOrLoadLightmap(const char* lmap1, const char* lmap2);
    CRsxSkyCube*        GetOrLoadSkyCube(const char* skyName);
    CRsxTexture*        GetTerrainDetailTexture();
    void                EnqueuePendingUpload(CRsxTexture* tex);
    void                FlushPendingUploads();
    void                ClearLevelResources();
    void                ClearAll();
    void                GetMemoryUsage(u32& totalBytes, u32& count) const;
    size_t              GetTotalBytesApprox() const { return m_TotalBytes.load(std::memory_order_relaxed); }
    const RsxTexHandle* GetWhiteTexture();

    xr_vector<ITexture*> FindTexture(const char* Name) const override;

private:
    mutable std::mutex                             m_Mx;
    std::unordered_map<std::string, CRsxTexture*>  m_Cache;
    std::unordered_map<std::string, CRsxTexture*>  m_LmapCache;
    std::unordered_map<std::string, CRsxSkyCube*>  m_SkyCache;
    std::mutex                                     m_PendingMx;
    xr_vector<CRsxTexture*>                        m_PendingUploads;
    std::atomic<size_t>                            m_TotalBytes{0};
    RsxTexHandle                                   m_WhiteTex{};
    CRsxTexture*                                   m_TerrainDetailTex   = nullptr;
    bool                                           m_TerrainDetailTried = false;
};

CRsxResourceManager& GetResourceManager();

} // namespace RsxRender
