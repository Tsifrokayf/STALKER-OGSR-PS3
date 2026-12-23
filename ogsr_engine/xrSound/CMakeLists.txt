# Linux build of xrSound. Source list is generated from xrSound.vcxproj — see
# CMakeSources.cmake and cmake/gen_module_sources.sh. Keep in sync with the Windows project;
# do not add sources here.
include(${CMAKE_CURRENT_SOURCE_DIR}/CMakeSources.cmake)

# OpenAL-Soft is vendored on Windows only as prebuilt binaries (3rd_party/Src/OpenAL_Soft/bin,
# .../libs — no source), so there's nothing to build from source on Linux. OpenAL-Soft is a
# cross-platform library that Linux distros ship as a system package (Arch: `openal`); link
# against that instead via CMake's bundled FindOpenAL module. The vendored AL/al.h, AL/alc.h
# headers under 3rd_party/Src/OpenAL_Soft/include/AL are used for the build regardless, same
# as on Windows, so the API surface xrSound compiles against doesn't drift from what MSVC sees.
if(NOT ANDROID AND NOT IOS AND NOT OGSR_VITA AND NOT OGSR_PS3) # Android/iOS: built from source; Vita: libopenal.a; PS3: native libaudio shim
    if(APPLE)
        # Prefer Homebrew openal-soft (full EFX support) over deprecated macOS OpenAL.framework.
        find_package(OpenAL CONFIG QUIET)
        if(NOT OpenAL_FOUND)
            find_package(OpenAL REQUIRED)
        endif()
    else()
        find_package(OpenAL REQUIRED)
    endif()
elseif(OGSR_VITA)
    add_library(OpenAL::OpenAL STATIC IMPORTED)
    set_target_properties(OpenAL::OpenAL PROPERTIES
        IMPORTED_LOCATION "$ENV{VITASDK}/arm-vita-eabi/lib/libopenal.a"
        INTERFACE_INCLUDE_DIRECTORIES "$ENV{VITASDK}/arm-vita-eabi/include"
        INTERFACE_LINK_LIBRARIES "SceAudio_stub;SceAudioIn_stub;pthread"
    )
elseif(OGSR_PS3)
    add_library(xr_ps3_openal STATIC ${OGSR_ENGINE_DIR}/cmake/ps3_compat/ps3_openal_shim.cpp)
    target_include_directories(xr_ps3_openal PRIVATE ${OGSR_3RD_PARTY_DIR}/OpenAL_Soft/include)
    target_link_libraries(xr_ps3_openal PUBLIC audio pthread)
    add_library(OpenAL::OpenAL ALIAS xr_ps3_openal)
endif()

add_library(xrSound STATIC ${XRSOUND_SOURCES})

target_include_directories(xrSound PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_include_directories(xrSound PRIVATE
    ${OGSR_3RD_PARTY_DIR}/OpenAL_Soft/include/AL
    ${OGSR_3RD_PARTY_DIR}/eax/Include
)

target_compile_definitions(xrSound PUBLIC
    XRSOUND_STATIC
)
target_compile_definitions(xrSound PRIVATE
    NDEBUG
    # eax.h has a portable OPENAL branch (see guids.cpp) that skips the DirectSound-only path
    # entirely when this is defined — this is how the module avoids <dsound.h> on Linux.
    OPENAL
)
# _WINDOWS/_USRDLL are in the vcxproj but unused anywhere in xrSound itself (no grep hits),
# same call as xrCore/xrCDB/xrParticles: left undefined for the Linux target.

target_link_libraries(xrSound PUBLIC
    xrCore
    xrCDB
    OpenAL::OpenAL
    vorbisfile
    vorbis
    ogg
)
