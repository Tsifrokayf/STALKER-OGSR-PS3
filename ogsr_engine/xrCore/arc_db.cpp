#include "stdafx.h"

#include "fs_internal.h"
#include "stream_reader.h"
#include "trivial_encryptor.h"

static IReader* open_archive_chunk(void* ptr, u32 ID, const char* archiveName, size_t archiveSize)
{
    const bool shouldDecrypt = !strstr(archiveName, ".xdb");

    u32 dwType = INVALID_SET_FILE_POINTER;
    DWORD read_byte;
    u32 dwPtr = SetFilePointer(ptr, 0, nullptr, FILE_BEGIN);
    R_ASSERT(dwPtr != INVALID_SET_FILE_POINTER, archiveName, Debug.error2string(GetLastError()));
    while (true)
    {
        bool res = ReadFile(ptr, &dwType, 4, &read_byte, nullptr);
        R_ASSERT(res && read_byte == 4, archiveName, Debug.error2string(GetLastError()));
        dwType = xr_le32(dwType);

        u32 tempSize = 0;
        res = ReadFile(ptr, &tempSize, 4, &read_byte, nullptr);
        tempSize = xr_le32(tempSize);
        size_t dwSize = tempSize;
        R_ASSERT(res && read_byte == 4, archiveName, Debug.error2string(GetLastError()));

        if ((dwType & ~CFS_CompressMark) == ID)
        {
            u8* src_data = xr_alloc<u8>(dwSize);
            res = ReadFile(ptr, src_data, dwSize, &read_byte, nullptr);
            R_ASSERT(res && read_byte == dwSize, archiveName, Debug.error2string(GetLastError()));
            if (dwType & CFS_CompressMark)
            {
                BYTE* dest{};
                size_t dest_sz{};

                if (shouldDecrypt)
                    g_trivial_encryptor.decode(src_data, dwSize, src_data); // Try WW key first

                bool result = _decompressLZ(&dest, &dest_sz, src_data, dwSize, archiveSize);

                if (!result && shouldDecrypt) // Let's try to decode with Rus key
                {
                    MsgDbg("~~[%s]: decoding of [%s] with WW key failed, trying RU key...", __FUNCTION__, archiveName);
                    g_trivial_encryptor.encode(src_data, dwSize, src_data); // rollback
                    g_trivial_encryptor.decode(src_data, dwSize, src_data, trivial_encryptor::key_flag::russian);
                    result = _decompressLZ(&dest, &dest_sz, src_data, dwSize, archiveSize);

                    if (!result)
                    {
                        g_trivial_encryptor.encode(src_data, dwSize, src_data, trivial_encryptor::key_flag::russian); // rollback

                        result = _decompressLZ(&dest, &dest_sz, src_data, dwSize, archiveSize);
                        if (result)
                            MsgDbg("--[%s]: found CS/COP archive [%s]", __FUNCTION__, archiveName);
                    }
                }
                
                CHECK_OR_EXIT(result, make_string("[%s] Can't decompress archive [%s]", __FUNCTION__, archiveName));

                xr_free(src_data);
                return xr_new<CTempReader>(dest, dest_sz, 0);
            }
            return xr_new<CTempReader>(src_data, dwSize, 0);
        }

        dwPtr = SetFilePointer(ptr, dwSize, nullptr, FILE_CURRENT);
        R_ASSERT(dwPtr != INVALID_SET_FILE_POINTER, archiveName, Debug.error2string(GetLastError()));
    }
}

void CLocatorAPI::archive::open_db()
{
    type = container::DB;

    hSrcMap = CreateFileMapping(hSrcFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    R_ASSERT(hSrcMap != INVALID_HANDLE_VALUE);
}

void CLocatorAPI::archive::index_db(CLocatorAPI& loc, const char* fs_entry_point) const
{
    IReader* hdr = open_archive_chunk(hSrcFile, 1, path.c_str(), size);
    R_ASSERT(hdr);
    RStringVec fv;
    while (!hdr->eof())
    {
        string_path name, full;
        string1024 buffer_start;
        size_t buffer_size = hdr->r_u16();
        VERIFY(buffer_size < sizeof(name) + 4 * sizeof(u32));
        VERIFY(buffer_size < sizeof(buffer_start));
        u8* buffer = (u8*)&*buffer_start;
        hdr->r(buffer, buffer_size);

        u32 size_real = xr_read_le32(buffer);
        buffer += sizeof(size_real);

        u32 size_compr = xr_read_le32(buffer);
        buffer += sizeof(size_compr);

        // Skip unused checksum
        buffer += sizeof(u32);

        size_t name_length = buffer_size - 4 * sizeof(u32);
        Memory.mem_copy(name, buffer, name_length);
        name[name_length] = 0;
        buffer += buffer_size - 4 * sizeof(u32);

        u32 ptr = xr_read_le32(buffer);
        buffer += sizeof(ptr);

        strconcat(sizeof(full), full, fs_entry_point, name);

        loc.Register(full, vfs_idx, ptr, size_real, size_compr, 0);
    }
    hdr->close();
}

#ifdef __PS3__
#include <unistd.h>
extern "C" int xr_ps3_is_vram_ptr(const void* p);

static bool ps3_pread_safe(int fd, u8* dst, size_t len, off_t off)
{
    // LV2 sys_fs_read requires XDR main-RAM destination buffers (not 0xC0000000 RSX VRAM),
    // so bounce VRAM-backed reads through a 128 KB XDR staging chunk.
    if (!xr_ps3_is_vram_ptr(dst))
    {
        size_t done = 0;
        while (done < len)
        {
            const ssize_t r = pread(fd, dst + done, len - done, off + (off_t)done);
            if (r <= 0)
                return false;
            done += static_cast<size_t>(r);
        }
        return true;
    }
    // Use a 16 KB stack bounce buffer (main thread has 1 MB stack, workers 512 KB):
    // zero XDR heap allocations so file reads can never fail even under tight XDR RAM.
    u8 stage[16384];
    size_t done = 0;
    bool ok = true;
    while (done < len)
    {
        const size_t n = std::min(sizeof(stage), len - done);
        const ssize_t r = pread(fd, stage, n, off + (off_t)done);
        if (r <= 0)
        {
            ok = false;
            break;
        }
        memcpy(dst + done, stage, static_cast<size_t>(r));
        done += static_cast<size_t>(r);
    }
    return ok;
}
#endif

IReader* CLocatorAPI::archive::read_db(const char* fname, const struct file& desc, u32 gran) const
{
#ifdef __PS3__
    const size_t comprSz = desc.size_compressed;
    const size_t realSz  = desc.size_real;
    u8* raw = xr_alloc<u8>(comprSz ? comprSz : 1);
    if (!raw)
    {
        fprintf(stderr, "[ogsr/ps3] read_db alloc FAILED fname='%s' compr=%u real=%u\n",
                fname ? fname : "(null)", (unsigned)comprSz, (unsigned)realSz);
        fflush(stderr);
        return nullptr;
    }
    if (comprSz > 0 && !ps3_pread_safe((int)(intptr_t)hSrcFile, raw, comprSz, (off_t)desc.ptr))
    {
        fprintf(stderr, "[ogsr/ps3] read_db pread FAILED fname='%s' ptr=%u compr=%u\n",
                fname ? fname : "(null)", (unsigned)desc.ptr, (unsigned)comprSz);
        fflush(stderr);
        xr_free(raw);
        return nullptr;
    }
    if (realSz == comprSz)
        return xr_new<CTempReader>(raw, realSz, 0);

    u8* dest = xr_alloc<u8>(realSz ? realSz : 1);
    if (!dest)
    {
        fprintf(stderr, "[ogsr/ps3] read_db decompress alloc FAILED fname='%s' real=%u\n",
                fname ? fname : "(null)", (unsigned)realSz);
        fflush(stderr);
        xr_free(raw);
        return nullptr;
    }
    rtc_decompress(dest, realSz, raw, comprSz);
    xr_free(raw);
    return xr_new<CTempReader>(dest, realSz, 0);
#else
    size_t start = (desc.ptr / gran) * gran;
    size_t end = (desc.ptr + desc.size_compressed) / gran;
    if ((desc.ptr + desc.size_compressed) % gran)
        end += 1;
    end *= gran;
    if (end > size)
        end = size;
    size_t sz = end - start;

    u8* ptr = (u8*)MapViewOfFile(hSrcMap, FILE_MAP_READ, 0, start, sz);
    if (!ptr)
    {
#ifdef __PS3__
        fprintf(stderr, "[ogsr/ps3] read_db MapViewOfFile FAILED fname='%s' real=%u compr=%u ptr=%u start=%zu sz=%zu arch_sz=%zu\n",
                fname ? fname : "(null)", (unsigned)desc.size_real, (unsigned)desc.size_compressed, (unsigned)desc.ptr, start, sz, size);
        fflush(stderr);
#endif
        VERIFY(ptr, "cannot create file mapping on file", fname);
        return nullptr;
    }

    size_t ptr_offs = desc.ptr - start;
    if (desc.size_real == desc.size_compressed)
        return xr_new<CPackReader>(ptr, ptr + ptr_offs, desc.size_real);

    // Compressed
    u8* dest = xr_alloc<u8>(desc.size_real);
#ifdef __PS3__
    if (!dest)
    {
        fprintf(stderr, "[ogsr/ps3] read_db xr_alloc FAILED fname='%s' real=%u compr=%u\n",
                fname ? fname : "(null)", (unsigned)desc.size_real, (unsigned)desc.size_compressed);
        fflush(stderr);
        UnmapViewOfFile(ptr);
        return nullptr;
    }
#endif
    rtc_decompress(dest, desc.size_real, ptr + ptr_offs, desc.size_compressed);

    auto* R = xr_new<CTempReader>(dest, desc.size_real, 0);
    UnmapViewOfFile(ptr);

    return R;
#endif
}

CStreamReader* CLocatorAPI::archive::stream_db(const char* fname, const struct file& desc) const
{
    R_ASSERT(desc.size_compressed == desc.size_real, make_string("cannot use stream reading for compressed data %s, do not compress data to be streamed", fname).c_str());

    CMapStreamReader* R = xr_new<CMapStreamReader>();
    R->construct(hSrcMap, desc.ptr, desc.size_compressed, size, FS_StreamWindowSize());
    return R;
}

void CLocatorAPI::archive::cleanup_db()
{

}

void CLocatorAPI::archive::close_db()
{
    CloseHandle(hSrcMap);
    hSrcMap = nullptr;
}
