# Linux build of the engine executable (XR_3DA_Vulkan.vcxproj). Source list is generated from
# the vcxproj — see CMakeSources.cmake and cmake/gen_module_sources.sh. Keep in sync with the
# Windows project; do not add sources here.
include(${CMAKE_CURRENT_SOURCE_DIR}/CMakeSources.cmake)

if(ANDROID)
    # Android: the engine is libmain.so; SDLActivity loads it and calls SDL_main (x_ray.cpp renames main).
    add_library(xr_3da SHARED ${XR3DA_SOURCES})
    set_target_properties(xr_3da PROPERTIES OUTPUT_NAME main)
else()
    add_executable(xr_3da ${XR3DA_SOURCES})
endif()

target_include_directories(xr_3da PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${OGSR_ENGINE_DIR}/xrOnlineNet
    ${OGSR_ENGINE_DIR}/Include
    # eax.h's OPENAL branch (sound-env editor bits compiled into the exe too).
    ${OGSR_3RD_PARTY_DIR}/OpenAL_Soft/include/AL
)
target_compile_definitions(xr_3da PRIVATE
    NDEBUG
)
# _WINDOWS: same call as every module — not carried over.

# The engine modules reference each other in cycles (xrGame <-> xrRenderVulkan <-> the exe's own
# objects via xrCore callbacks, etc.): MSVC's linker resolves that for free, GNU ld needs the
# archives rescanned as a group.
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    # devkitPro's toolchain does not implement LINK_GROUP:RESCAN; spell the group out.
    target_link_libraries(xr_3da PRIVATE
        -Wl,--start-group xrGame xrRenderVulkan xrSound xrParticles xrCDB Luabind xrCore squashfs lzo xr_nx_libc -Wl,--end-group)
elseif(OGSR_VITA)
    target_link_libraries(xr_3da PRIVATE
        -Wl,--start-group xrGame xrRenderVitaGL xrSound xrParticles xrCDB Luabind xrCore squashfs lzo xr_vita_libc -Wl,--end-group)
elseif(OGSR_PS3)
    target_link_libraries(xr_3da PRIVATE
        -Wl,--start-group xrGame xrRenderRSX xrSound xrParticles xrCDB Luabind xrCore squashfs lzo xr_ps3_libc -Wl,--end-group)
elseif(APPLE)
    # Apple ld64 resolves static archive cycles natively and does not support GNU --start-group.
    target_link_libraries(xr_3da PRIVATE
        xrGame xrRenderVulkan xrSound xrParticles xrCDB Luabind xrCore)
    # Ensure a generous 16 MB main-thread stack on macOS & iOS (iOS defaults to 1 MB).
    target_link_options(xr_3da PRIVATE -Wl,-stack_size,0x1000000)
else()
    target_link_libraries(xr_3da PRIVATE
        "$<LINK_GROUP:RESCAN,xrGame,xrRenderVulkan,xrSound,xrParticles,xrCDB,Luabind,xrCore>")
endif()
target_link_libraries(xr_3da PRIVATE
    luajit
    ode
    theora
    imgui
    RmlUi::Core
)
if(TARGET GameNetworkingSockets::static)
    target_link_libraries(xr_3da PRIVATE GameNetworkingSockets::static)
endif()
if(OGSR_NGX_LIBRARY)
    target_link_libraries(xr_3da PRIVATE ${OGSR_NGX_LIBRARY} ${CMAKE_DL_LIBS})
endif()

if(OGSR_VITA)
    get_target_property(_xr_srcs xr_3da SOURCES)
    list(FILTER _xr_srcs EXCLUDE REGEX "[Xx]r_input\\.cpp$")
    set_property(TARGET xr_3da PROPERTY SOURCES ${_xr_srcs})
    target_sources(xr_3da PRIVATE xr_input_sdl.cpp vita/xr_vita_pad.c)
    # Link vitaGL + OpenAL Soft + PS Vita OS stubs in exact static dependency order
    target_link_libraries(xr_3da PRIVATE
        vitaGL
        vitaShaRK
        SceShaccCgExt
        mathneon
        SceGxm_stub
        SceDisplay_stub
        SceCtrl_stub
        SceTouch_stub
        SceAudio_stub
        SceAudioIn_stub
        ScePower_stub
        SceAppMgr_stub
        SceCommonDialog_stub
        SceSysmodule_stub
        SceKernelDmacMgr_stub
        SceShaccCg_stub
        taihen_stub
        xr_vita_libc
        -Wl,--whole-archive
        pthread
        -Wl,--no-whole-archive
        m
    )
    target_link_options(xr_3da PRIVATE -Wl,-u,pthread_cancel -Wl,-u,_vita_force_pthread_refs -Wl,--wrap=pthread_create)
elseif(OGSR_PS3)
    get_target_property(_xr_srcs xr_3da SOURCES)
    list(FILTER _xr_srcs EXCLUDE REGEX "[Xx]r_input\\.cpp$")
    set_property(TARGET xr_3da PROPERTY SOURCES ${_xr_srcs})
    target_sources(xr_3da PRIVATE xr_input_sdl.cpp ps3/xr_ps3_pad.c)
    target_link_libraries(xr_3da PRIVATE
        rsx
        gcm_sys
        io
        audio
        sysutil
        sysmodule
        sysfs
        xr_ps3_libc
        -Wl,--whole-archive
        pthread
        -Wl,--no-whole-archive
        lv2
        m
    )
    target_link_options(xr_3da PRIVATE
        -T "${OGSR_ENGINE_DIR}/cmake/ps3_compat/lv2_ogsr.ld"
        -Wl,-u,pthread_cancel
        -Wl,-u,_ps3_force_pthread_refs
        -Wl,--wrap=pthread_create
        -Wl,--wrap=dup
        -Wl,--wrap=close
        -Wl,--wrap=pte_osSemaphoreCancellablePend
        -Wl,--wrap=pthread_rwlock_init
        -Wl,--wrap=pthread_rwlock_destroy
        -Wl,--wrap=pthread_rwlock_rdlock
        -Wl,--wrap=pthread_rwlock_tryrdlock
        -Wl,--wrap=pthread_rwlock_wrlock
        -Wl,--wrap=pthread_rwlock_trywrlock
        -Wl,--wrap=pthread_rwlock_unlock
        -Wl,--wrap=pthread_mutex_init
        -Wl,--wrap=pthread_mutex_destroy
        -Wl,--wrap=pthread_mutex_lock
        -Wl,--wrap=pthread_mutex_trylock
        -Wl,--wrap=pthread_mutex_timedlock
        -Wl,--wrap=pthread_mutex_unlock
        -Wl,--wrap=pthread_cond_init
        -Wl,--wrap=pthread_cond_destroy
        -Wl,--wrap=pthread_cond_wait
        -Wl,--wrap=pthread_cond_timedwait
        -Wl,--wrap=pthread_cond_signal
        -Wl,--wrap=pthread_cond_broadcast
        -Wl,--wrap=malloc
        -Wl,--wrap=calloc
        -Wl,--wrap=free
        -Wl,--wrap=realloc
        -Wl,--wrap=abort
    )
elseif(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    # Xr_input.cpp is an inert stub off-MSVC: use SDL2 keyboard/mouse/gamepad/touch backend on
    # Android, iOS, macOS, and Linux (Steam Deck / PC / ARM64).
    get_target_property(_xr_srcs xr_3da SOURCES)
    list(FILTER _xr_srcs EXCLUDE REGEX "[Xx]r_input\\.cpp$")
    set_property(TARGET xr_3da PROPERTY SOURCES ${_xr_srcs})
    target_sources(xr_3da PRIVATE xr_input_sdl.cpp android/xr_android_pad.cpp)
    target_link_libraries(xr_3da PRIVATE SDL2::SDL2)
    if(ANDROID)
        target_link_libraries(xr_3da PRIVATE log android)
        # A missing symbol must fail the link, not the System.loadLibrary() on the phone.
        target_link_options(xr_3da PRIVATE -Wl,--no-undefined)
    elseif(IOS)
        target_link_libraries(xr_3da PRIVATE
            SDL2::SDL2main
            "-framework Foundation"
            "-framework UIKit"
            "-framework Metal"
            "-framework QuartzCore"
            "-framework IOSurface"
            "-framework CoreGraphics"
            "-framework CoreFoundation"
            "-framework AudioToolbox"
            "-framework CoreAudio"
            "-framework AVFoundation"
            "-framework GameController"
            "-framework CoreHaptics"
            "-framework CoreMotion"
            "-framework CoreBluetooth"
            "-framework CoreVideo"
            "-framework OpenGLES"
            c++
        )
    elseif(APPLE)
        target_link_libraries(xr_3da PRIVATE
            "-framework Foundation"
            "-framework CoreFoundation"
            "-framework AudioToolbox"
            "-framework CoreAudio"
        )
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    # Horizon HID lives in a C file: <switch.h> collides with the engine's types in C++ TUs.
    # xr_nx_sdl_audio.c: the SDL audio entry points OpenAL Soft needs, on libnx audout (no SDL library linked).
    target_sources(xr_3da PRIVATE nx/xr_nx_pad.c nx/xr_nx_sdl_audio.c nx/xr_nx_throw.cpp nx/xr_nx_prof.cpp nx/xr_nx_overlay.cpp)
    # xr_nx_link.c: live log + console commands over Wi-Fi (TCP 7000), see the file header.
    target_sources(xr_3da PRIVATE nx/xr_nx_link.c)
    # upd_http_nx.c: the updater's HTTPS (sockets + the console's ssl service), see xr_update.h.
    target_sources(xr_3da PRIVATE update/upd_http_nx.c)
    # xr_nx_rwlock.c: std::shared_mutex (pthread_rwlock) without a kernel call per unlock -- see the file header.
    target_sources(xr_3da PRIVATE nx/xr_nx_rwlock.c)
    # xr_nx_swkbd.c: the console keyboard applet for the edit boxes of script dialogs (ui_rml_inv.cpp).
    target_sources(xr_3da PRIVATE nx/xr_nx_swkbd.c)
    target_link_options(xr_3da PRIVATE -Wl,--wrap=pthread_rwlock_rdlock -Wl,--wrap=pthread_rwlock_wrlock -Wl,--wrap=pthread_rwlock_unlock -Wl,--wrap=pthread_rwlock_tryrdlock -Wl,--wrap=pthread_rwlock_trywrlock)
    # xr_nx_prof.cpp: every thread (pthreads too) and the libnx calls that cost IPC (nx_prof.txt / nx_cores.txt).
    target_link_options(xr_3da PRIVATE -Wl,--wrap=threadCreate -Wl,--wrap=threadClose -Wl,--wrap=nvFenceWait -Wl,--wrap=nvGpuChannelKickoff -Wl,--wrap=nwindowQueueBuffer -Wl,--wrap=nwindowDequeueBuffer -Wl,--wrap=svcSleepThread -Wl,--wrap=armDCacheClean)
    # Xr_input.cpp is an inert stub off-MSVC (CInput::OnFrame is empty): swap in the real pad backend.
    get_target_property(_xr_srcs xr_3da SOURCES)
    list(FILTER _xr_srcs EXCLUDE REGEX "[Xx]r_input\\.cpp$")
    set_property(TARGET xr_3da PROPERTY SOURCES ${_xr_srcs})
    target_sources(xr_3da PRIVATE xr_input_sdl.cpp)
    # Log every C++ throw (type + call chain) into stderr.log: the NRO has no debugger.
    target_link_options(xr_3da PRIVATE -Wl,--wrap=__cxa_throw -Wl,--wrap=_ZNSt6thread6detachEv -Wl,--wrap=open -Wl,--wrap=close -Wl,--wrap=dup -Wl,--wrap=pthread_create -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=memalign -Wl,--wrap=aligned_alloc -Wl,--wrap=posix_memalign -Wl,--wrap=free -Wl,--wrap=vkAllocateMemory -Wl,--wrap=vkFreeMemory -Wl,--wrap=vkCmdDrawIndexedIndirectCount -Wl,--wrap=vkCmdDrawIndirectCount -Wl,--wrap=vkCmdCopyBuffer -Wl,--wrap=vkCmdFillBuffer -Wl,--wrap=vkCmdUpdateBuffer -Wl,--wrap=vkCmdCopyImageToBuffer -Wl,--wrap=vkCmdCopyBufferToImage -Wl,--wrap=vkCmdCopyImage -Wl,--wrap=vkCmdBlitImage -Wl,--wrap=vkCmdClearColorImage -Wl,--wrap=vkCmdResetQueryPool -Wl,--wrap=vkCmdPipelineBarrier -Wl,--wrap=vkCmdPipelineBarrier2 -Wl,--wrap=vkCmdDispatch)
    target_include_directories(xr_3da PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # The --wrap targets live here: keep them out of LTO so the linker sees real __wrap_/__real_ symbols.
    set_source_files_properties(nx/xr_nx_throw.cpp nx/xr_nx_prof.cpp nx/xr_nx_overlay.cpp nx/xr_nx_pad.c nx/xr_nx_sdl_audio.c nx/xr_nx_rwlock.c
                                PROPERTIES COMPILE_OPTIONS "-fno-lto")
    if(NX_SECTION_ORDER)
        target_link_options(xr_3da PRIVATE "-Wl,--section-ordering-file=${NX_SECTION_ORDER}")
        set_property(TARGET xr_3da APPEND PROPERTY LINK_DEPENDS ${NX_SECTION_ORDER})
    endif()
    target_link_options(xr_3da PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/xr_3da.map")

    # elf -> .nro (homebrew menu / Title Override launch). Target: xr_3da_nro -> ogsr.nro.
    nx_generate_nacp(OUTPUT ogsr.nacp NAME "S.T.A.L.K.E.R. OGSR" AUTHOR "Tsifrokayf" VERSION "2.0.30")
    nx_create_nro(xr_3da NACP ogsr.nacp OUTPUT ogsr.nro)
endif()
