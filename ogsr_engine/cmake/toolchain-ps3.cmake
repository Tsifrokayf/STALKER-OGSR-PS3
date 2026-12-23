# CMake cross-compilation toolchain for PlayStation 3 (Cell PPU PowerPC64 Big-Endian + PSL1GHT/RSX)
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

if(NOT DEFINED ENV{PS3DEV})
    if(EXISTS "/tmp/ps3dev/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
        set(ENV{PS3DEV} "/tmp/ps3dev/ps3dev")
    elseif(EXISTS "/usr/local/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
        set(ENV{PS3DEV} "/usr/local/ps3dev")
    endif()
endif()
if(NOT DEFINED ENV{PSL1GHT})
    set(ENV{PSL1GHT} "$ENV{PS3DEV}")
endif()

set(PS3DEV "$ENV{PS3DEV}" CACHE PATH "Path to ps3dev root" FORCE)
set(PSL1GHT "$ENV{PSL1GHT}" CACHE PATH "Path to PSL1GHT root" FORCE)

set(CMAKE_SYSTEM_NAME "Generic")
set(CMAKE_SYSTEM_PROCESSOR "powerpc64")

set(CMAKE_C_COMPILER   "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc")
set(CMAKE_CXX_COMPILER "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-g++")
set(CMAKE_ASM_COMPILER "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc")
set(CMAKE_AR           "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-ar" CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB       "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-ranlib" CACHE FILEPATH "" FORCE)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH "${PS3DEV}/ppu" "${PS3DEV}/portlibs/ppu")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

set(OGSR_PS3 ON CACHE BOOL "Building for PlayStation 3 (PSL1GHT + RSX)" FORCE)

set(_PS3_ARCH_FLAGS "-mcpu=cell -mhard-float -fno-pic -fno-pie -D__PS3__=1 -D__ps3__=1 -DPS3=1 -D__lv2ppu__=1 -D_GLIBCXX_HAS_GTHREADS=1 -D_GLIBCXX_USE_SCHED_YIELD=1 -D_GLIBCXX11_USE_C99_STDIO=1 -D_GLIBCXX11_USE_C99_STDLIB=1 -D_GLIBCXX_USE_C99=1 -fno-strict-aliasing -ffunction-sections -fdata-sections -isystem ${CMAKE_CURRENT_LIST_DIR}/ps3_compat/include -isystem ${PS3DEV}/ppu/include -isystem ${PS3DEV}/portlibs/ppu/include")
set(CMAKE_C_FLAGS_INIT   "${_PS3_ARCH_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${_PS3_ARCH_FLAGS} -Wno-deprecated-declarations -Wno-unknown-pragmas -Wno-comment -Wno-class-memaccess -Wno-changes-meaning -Wno-comma-subscript -Wno-conversion-null -Wno-psabi")
set(CMAKE_C_FLAGS_RELEASE   "-O2 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-L${PS3DEV}/ppu/lib -L${PS3DEV}/portlibs/ppu/lib -Wl,--gc-sections")
