# Linux build of the OGSR engine. The Windows build stays on the .sln/.vcxproj tree in
# this same directory (MSVC ignores this file); this is a parallel, Linux-only target.
#
# Each module's source list is generated FROM its .vcxproj (see cmake/gen_module_sources.sh),
# so the Linux file list can't silently drift from what MSBuild compiles. Re-run the generator
# after adding/removing/excluding a source file on the Windows side.
#
# Status (2026-09-24): the whole engine links into one Linux executable (xr_3da) on g++ and
# clang++, every third-party lib built from the vendored source (GameNetworkingSockets: vendored
# source + distro OpenSSL/protobuf). Streamline and FidelityFX are Windows-only (reported unavailable).
cmake_minimum_required(VERSION 3.24)  # CMAKE_FIND_PACKAGE_REDIRECTS_DIR (freetype for RmlUi)

project(ogsr_engine_linux CXX C)

if(NOT UNIX AND NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch" AND NOT OGSR_VITA AND NOT OGSR_PS3)
    message(FATAL_ERROR "ogsr_engine/CMakeLists.txt is the non-Windows port build; use the .sln on Windows.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(OGSR_VITA OR OGSR_PS3)
    # PS Vita / PS3 console ELFs require non-PIC static relocations
    set(CMAKE_POSITION_INDEPENDENT_CODE OFF)
else()
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

set(OGSR_ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(OGSR_ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(OGSR_3RD_PARTY_DIR ${OGSR_ROOT_DIR}/3rd_party/Src)

set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
# xrCore/xrMemory.cpp defines the global operator new/delete itself (on top of mi_malloc);
# mimalloc's own override would define them a second time (multiple definition at link).
set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)
if(ANDROID OR IOS)
    # Mobile (Android / iOS): avoid initial-exec TLS and non-baseline ARM instructions,
    # and skip cross-compile try_run endianness probe (little-endian).
    set(MI_LOCAL_DYNAMIC_TLS ON CACHE BOOL "" FORCE)
    set(MI_OPT_ARCH OFF CACHE BOOL "" FORCE)
    set(MI_BIG_ENDIAN_EXITCODE "1" CACHE STRING "" FORCE)
    set(MI_BIG_ENDIAN_EXITCODE__TRYRUN_OUTPUT "" CACHE STRING "" FORCE)
endif()
if(APPLE)
    # Headers carry MSVC `#pragma comment(lib, "Luabind.lib")`; prevent Apple Clang from emitting
    # Mach-O LC_LINKER_OPTION commands for Windows .lib names. Also silence legacy X-Ray warnings
    # so AppleClang doesn't spend minutes formatting tens of megabytes of diagnostics.
    add_compile_options(-fno-autolink -Wno-inconsistent-missing-override -Wno-deprecated-declarations -Wno-undefined-inline -Wno-macro-redefined -Wno-unknown-pragmas -Wno-comment)
endif()
if(OGSR_SWITCH)
    # Whole-program build options for the NRO (from the nfsmw-nx port: LTO + PGO + hot-function order ~ +12 % fps there).
    # All OFF by default: a plain configure builds exactly as before. They go before every add_subdirectory so the
    # third-party libraries get them too.
    option(NX_LTO "Link-time optimization of the whole NRO" OFF)
    option(NX_PGO_GEN "Instrument for PGO: the console writes .gcda files to sdmc:/ogsr_pgo every 180 s" OFF)
    set(NX_PGO_USE "" CACHE PATH "Directory with the .gcda files copied back from sdmc:/ogsr_pgo")
    set(NX_SECTION_ORDER "" CACHE FILEPATH "ld --section-ordering-file (hot functions first; starts with KEEP(*(.crt0)))")
    option(NX_FRAME_POINTERS "Keep x29 frame records so nx_prof.txt stack samples walk past the first frame" OFF)
    if(NX_LTO)
        add_compile_options(-flto=2 -fno-fat-lto-objects)
        add_link_options(-flto=2 -flto-partition=balanced -ffunction-sections)
        # xxHash (zstd, lz4) picks the type-punning read mode for GCC; inlined across units by LTO+PGO it read keys
        # before they were written in the nfsmw-nx port. Use the memcpy mode.
        add_compile_definitions(XXH_FORCE_MEMORY_ACCESS=0)
    endif()
    if(NX_PGO_GEN)
        # -fprofile-update=single and no value profiling: the atomic/TLS counter variants crash before main on Horizon
        # (tpidr_el0 is 0). The gcda path keeps only the part below the build dir, so NX_PGO_USE can find them.
        add_compile_options(-fprofile-generate=sdmc:/ogsr_pgo -fprofile-update=single -fno-profile-values
                            -fprofile-prefix-path=${CMAKE_BINARY_DIR})
        add_link_options(-fprofile-generate=sdmc:/ogsr_pgo)
        add_compile_definitions(NX_PGO_GEN=1)
    elseif(NX_PGO_USE)
        add_compile_options(-fprofile-use=${NX_PGO_USE} -fprofile-partial-training -fprofile-correction
                            -Wno-missing-profile -fprofile-prefix-path=${CMAKE_BINARY_DIR})
        add_link_options(-fprofile-use=${NX_PGO_USE})
    endif()
    if(NX_FRAME_POINTERS)
        add_compile_options(-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)
    endif()
    # libc gaps of newlib/libnx (pread, sysconf, ...): see cmake/nx_compat/nx_libc_shims.c
    add_library(xr_nx_libc STATIC ${CMAKE_CURRENT_SOURCE_DIR}/cmake/nx_compat/nx_libc_shims.c)
endif()
if(OGSR_VITA)
    add_library(xr_vita_libc STATIC ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vita_compat/vita_libc_shims.c)
endif()
if(OGSR_PS3)
    add_library(xr_ps3_libc STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ps3_compat/ps3_libc_shims.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ps3_compat/ps3_gthread_cxx.cpp
    )
endif()
if(NOT OGSR_SWITCH AND NOT OGSR_VITA AND NOT OGSR_PS3) # Horizon/Vita/PS3 have no mmap: see xrCore/xrMemory.cpp
    add_subdirectory(${OGSR_3RD_PARTY_DIR}/mimalloc/mimalloc ${CMAKE_BINARY_DIR}/mimalloc)
endif()
if(ANDROID)
    # Android (NDK, arm64-v8a; configure with the NDK's android.toolchain.cmake, see cmake/android/build.sh).
    # The distro packages the Linux build takes (SDL2, OpenAL) don't exist here: build both from their
    # release sources. SDL2 stays a shared library -- SDLActivity loads libSDL2.so before libmain.so
    # (the engine), and its JNI entry points must not be dropped by a static link.
    # Headers carry `#pragma comment(lib, "Luabind.lib")` (MSVC); clang turns it into ELF .deplibs and lld fails on
    # "Luabind.lib not found" -- same as cmake/toolchain-aarch64-linux-clang.cmake.
    # Also enforce 16 KB ELF page alignment required on modern arm64 Android 15+ devices.
    add_link_options(-Wl,--no-dependent-libraries -Wl,--error-limit=0 -Wl,-z,max-page-size=16384)
    set(OGSR_SDL2_DIR "" CACHE PATH "SDL2 release source tree (2.30.x)")
    set(OGSR_OPENAL_DIR "" CACHE PATH "OpenAL Soft release source tree (1.24.x)")
    if(NOT EXISTS "${OGSR_SDL2_DIR}/CMakeLists.txt" OR NOT EXISTS "${OGSR_OPENAL_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "Android: set OGSR_SDL2_DIR and OGSR_OPENAL_DIR to the SDL2 / OpenAL Soft source trees.")
    endif()
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    add_subdirectory(${OGSR_SDL2_DIR} ${CMAKE_BINARY_DIR}/SDL2 EXCLUDE_FROM_ALL)
    # OpenAL Soft: static, OpenSL ES backend (Oboe would need its own source tree), no tools.
    set(LIBTYPE STATIC)
    foreach(al_opt ALSOFT_UTILS ALSOFT_EXAMPLES ALSOFT_TESTS ALSOFT_INSTALL ALSOFT_INSTALL_CONFIG ALSOFT_INSTALL_HRTF_DATA
                   ALSOFT_INSTALL_AMBDEC_PRESETS ALSOFT_INSTALL_EXAMPLES ALSOFT_INSTALL_UTILS ALSOFT_BACKEND_OBOE)
        set(${al_opt} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(ALSOFT_REQUIRE_OPENSL ON CACHE BOOL "" FORCE)
    add_subdirectory(${OGSR_OPENAL_DIR} ${CMAKE_BINARY_DIR}/openal EXCLUDE_FROM_ALL)
elseif(IOS)
    # iOS / iPadOS (arm64): static SDL2 (UIKit + Metal/Vulkan) + static OpenAL Soft (CoreAudio) + static MoltenVK.
    set(OGSR_SDL2_DIR "" CACHE PATH "SDL2 release source tree (2.30.x)")
    set(OGSR_OPENAL_DIR "" CACHE PATH "OpenAL Soft release source tree (1.24.x)")
    set(OGSR_MOLTENVK_LIB "" CACHE FILEPATH "Path to MoltenVK ios-arm64 libMoltenVK.a")
    set(OGSR_VULKAN_INCLUDE_DIR "" CACHE PATH "Path to Vulkan headers include directory")
    if(NOT EXISTS "${OGSR_SDL2_DIR}/CMakeLists.txt" OR NOT EXISTS "${OGSR_OPENAL_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "iOS: set OGSR_SDL2_DIR and OGSR_OPENAL_DIR to the SDL2 / OpenAL Soft source trees.")
    endif()
    if(NOT EXISTS "${OGSR_MOLTENVK_LIB}" OR NOT EXISTS "${OGSR_VULKAN_INCLUDE_DIR}/vulkan/vulkan.h")
        message(FATAL_ERROR "iOS: set OGSR_MOLTENVK_LIB and OGSR_VULKAN_INCLUDE_DIR.")
    endif()
    add_library(Vulkan::Vulkan STATIC IMPORTED GLOBAL)
    set_target_properties(Vulkan::Vulkan PROPERTIES
        IMPORTED_LOCATION "${OGSR_MOLTENVK_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${OGSR_VULKAN_INCLUDE_DIR}"
    )
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
    set(SDL_METAL ON CACHE BOOL "" FORCE)
    set(SDL_VULKAN ON CACHE BOOL "" FORCE)
    add_subdirectory(${OGSR_SDL2_DIR} ${CMAKE_BINARY_DIR}/SDL2 EXCLUDE_FROM_ALL)
    # Provide SDL2::SDL2 alias pointing to SDL2::SDL2-static so downstream modules link uniformly.
    if(NOT TARGET SDL2::SDL2 AND TARGET SDL2::SDL2-static)
        add_library(SDL2::SDL2 ALIAS SDL2-static)
    endif()
    # SDL2 includes are written as <SDL2/SDL.h> across the engine; provide a generated SDL2/ header dir.
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/sdl2_include_shim")
    if(NOT EXISTS "${CMAKE_BINARY_DIR}/sdl2_include_shim/SDL2")
        file(CREATE_LINK "${OGSR_SDL2_DIR}/include" "${CMAKE_BINARY_DIR}/sdl2_include_shim/SDL2" SYMBOLIC)
    endif()
    target_include_directories(SDL2-static INTERFACE "${CMAKE_BINARY_DIR}/sdl2_include_shim")
    # OpenAL Soft: static, CoreAudio backend, no tools.
    set(LIBTYPE STATIC)
    foreach(al_opt ALSOFT_UTILS ALSOFT_EXAMPLES ALSOFT_TESTS ALSOFT_INSTALL ALSOFT_INSTALL_CONFIG ALSOFT_INSTALL_HRTF_DATA
                   ALSOFT_INSTALL_AMBDEC_PRESETS ALSOFT_INSTALL_EXAMPLES ALSOFT_INSTALL_UTILS ALSOFT_BACKEND_PORTAUDIO
                   ALSOFT_BACKEND_PULSEAUDIO ALSOFT_BACKEND_PIPEWIRE ALSOFT_BACKEND_SDL2 ALSOFT_BACKEND_JACK)
        set(${al_opt} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(ALSOFT_BACKEND_COREAUDIO ON CACHE BOOL "" FORCE)
    set(ALSOFT_REQUIRE_COREAUDIO ON CACHE BOOL "" FORCE)
    # AppleClang on iOS has built-in lock-free atomics (no libatomic.dylib); prevent STATIC_LIBRARY try_compile false positive.
    set(HAVE_LIBATOMIC FALSE CACHE BOOL "" FORCE)
    add_subdirectory(${OGSR_OPENAL_DIR} ${CMAKE_BINARY_DIR}/openal EXCLUDE_FROM_ALL)
elseif(NOT OGSR_SWITCH AND NOT OGSR_VITA AND NOT OGSR_PS3)
    # Linux / macOS: find system/Homebrew SDL2 at top-level so xrRenderVulkan, xrGame, and xr_3da all see SDL2::SDL2.
    find_package(SDL2 REQUIRED)
endif()
add_subdirectory(${OGSR_3RD_PARTY_DIR}/Xiph/libogg ${CMAKE_BINARY_DIR}/libogg)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/Xiph/libvorbis ${CMAKE_BINARY_DIR}/libvorbis)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/Xiph/libtheora ${CMAKE_BINARY_DIR}/libtheora)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/zstd ${CMAKE_BINARY_DIR}/zstd)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/lz4 ${CMAKE_BINARY_DIR}/lz4)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/lzo ${CMAKE_BINARY_DIR}/lzo)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/libsquashfs ${CMAKE_BINARY_DIR}/libsquashfs)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/ode ${CMAKE_BINARY_DIR}/ode)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/imgui ${CMAKE_BINARY_DIR}/imgui)

# freetype + RmlUi through their own upstream CMake, with the options the Windows build used
# (3rd_party/Src/{freetype,RmlUi}/build/CMakeCache.txt): static, no optional codecs, core only.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
foreach(ft_opt FT_DISABLE_ZLIB FT_DISABLE_BZIP2 FT_DISABLE_PNG FT_DISABLE_HARFBUZZ FT_DISABLE_BROTLI)
    set(${ft_opt} ON CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(${OGSR_3RD_PARTY_DIR}/freetype ${CMAKE_BINARY_DIR}/freetype EXCLUDE_FROM_ALL)
# RmlUi does find_package(Freetype). Point it at the vendored target instead of the system
# library (CMake >= 3.24 checks the redirects dir before any Find module).
add_library(Freetype::Freetype ALIAS freetype)
file(WRITE ${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/freetype-config.cmake "set(Freetype_FOUND TRUE)\nset(FREETYPE_FOUND TRUE)\n")
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
add_subdirectory(${OGSR_3RD_PARTY_DIR}/RmlUi ${CMAKE_BINARY_DIR}/RmlUi EXCLUDE_FROM_ALL)
if(OGSR_PS3)
    # newlib hides C99 snprintf/strtoll/lldiv_t under __STRICT_ANSI__ (-std=c++14); use -std=gnu++14.
    set_target_properties(rmlui_core PROPERTIES CXX_EXTENSIONS ON)
endif()

# Online play (GameNetworkingSockets) is optional. The game code never touches the library: it
# goes through the null-by-default hook table in xrOnlineNet/NET_GNS_Transport.h, so a build
# without it is a stock single-player engine. Off by default on arm64 (Switch: no online play,
# and GNS drags in protobuf + ~60 abseil .so files); ON elsewhere. -DOGSR_WITH_GNS=ON/OFF overrides.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64|arm|powerpc)")
    set(_ogsr_gns_default OFF)
else()
    set(_ogsr_gns_default ON)
endif()
option(OGSR_WITH_GNS "Build and link GameNetworkingSockets (online play)" ${_ogsr_gns_default})

if(OGSR_WITH_GNS)
    # GameNetworkingSockets: the vendored source (3rd_party/GameNetworkingSockets, gitignored —
    # on Windows it is built by hand against vcpkg) with the same feature set as the Windows build
    # (build_static/CMakeCache.txt: static, no ICE, reference ed25519). Differences: OpenSSL instead
    # of BCrypt for AES/SHA (BCrypt is Windows-only), protobuf from the distro (Arch: `protobuf`).
    set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ENABLE_ICE OFF CACHE BOOL "" FORCE)
    set(USE_CRYPTO "OpenSSL" CACHE STRING "" FORCE)
    set(USE_CRYPTO25519 "Reference" CACHE STRING "" FORCE)
    add_subdirectory(${OGSR_ROOT_DIR}/3rd_party/GameNetworkingSockets ${CMAKE_BINARY_DIR}/GameNetworkingSockets EXCLUDE_FROM_ALL)
endif()

# DLSS/NGX: NVIDIA ships a Linux static lib for x86_64 only. Elsewhere (arm64/Apple/Switch) the
# DLSS path has to report "unavailable" at compile time instead.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND NOT APPLE AND EXISTS "${OGSR_3RD_PARTY_DIR}/NVIDIA_DLSS/DLSS/lib/Linux_x86_64/libnvsdk_ngx.a")
    set(OGSR_NGX_LIBRARY ${OGSR_3RD_PARTY_DIR}/NVIDIA_DLSS/DLSS/lib/Linux_x86_64/libnvsdk_ngx.a)
endif()

add_subdirectory(xrCore)
add_subdirectory(xrCDB)
add_subdirectory(xrParticles)
add_subdirectory(xrSound)
if(OGSR_VITA)
    # PS Vita: link official VitaSDK 32-bit ARMv7 LuaJIT 2.1 static library with OGSR's headers & GC shims
    add_library(luajit INTERFACE)
    target_include_directories(luajit INTERFACE ${OGSR_ENGINE_DIR}/LuaJIT/src)
    target_link_libraries(luajit INTERFACE "$ENV{VITASDK}/arm-vita-eabi/lib/libluajit-5.1.a" xr_vita_libc m)
elseif(OGSR_PS3)
    # PS3 (64-bit Big-Endian PowerPC64): pure-C Lua 5.1.5 + BitOp/JIT/OGSR GC compat layer
    add_subdirectory(${OGSR_3RD_PARTY_DIR}/lua51 ${CMAKE_BINARY_DIR}/lua51)
else()
    add_subdirectory(LuaJIT/src ${CMAKE_BINARY_DIR}/LuaJIT)
endif()
add_subdirectory(Luabind)
if(OGSR_VITA)
    add_subdirectory(Layers/xrRenderVitaGL)
elseif(OGSR_PS3)
    add_subdirectory(Layers/xrRenderRSX)
else()
    add_subdirectory(Layers/xrRenderVulkan)
endif()
add_subdirectory(xrGame)
add_subdirectory(xr_3da)
