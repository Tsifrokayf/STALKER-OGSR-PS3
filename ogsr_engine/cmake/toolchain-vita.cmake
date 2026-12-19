# CMake cross-compilation toolchain for PlayStation Vita (ARMv7 Cortex-A9 NEON + vitaGL)
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

if(NOT DEFINED ENV{VITASDK})
    get_filename_component(_OGSR_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
    if(EXISTS "${_OGSR_ROOT}/vitasdk/share/vita.toolchain.cmake")
        set(ENV{VITASDK} "${_OGSR_ROOT}/vitasdk")
    else()
        set(ENV{VITASDK} "/usr/local/vitasdk")
    endif()
endif()

include("$ENV{VITASDK}/share/vita.toolchain.cmake")

set(OGSR_VITA ON CACHE BOOL "Building for PlayStation Vita (vitaSDK + vitaGL)" FORCE)
set(CMAKE_SYSTEM_PROCESSOR "armv7-a" CACHE STRING "" FORCE)

# ARM Cortex-A9 + NEON hard-float flags; non-PIC required for vita-elf-create; -Os minimizes RAM code footprint
set(_VITA_ARCH_FLAGS "-marm -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard -fno-pic -fno-pie -D__vita__=1 -DVITA=1 -fno-strict-aliasing -ffunction-sections -fdata-sections -Wno-psabi")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${_VITA_ARCH_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${_VITA_ARCH_FLAGS} -Wno-deprecated-declarations -Wno-unknown-pragmas -Wno-comment -Wno-class-memaccess -Wno-changes-meaning -Wno-comma-subscript -Wno-conversion-null")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")
