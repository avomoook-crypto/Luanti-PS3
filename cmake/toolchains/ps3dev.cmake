# CMake toolchain file for the PS3DEV / PSL1GHT PPU toolchain.
#
# Usage:
#   export PS3DEV=/usr/local/ps3dev
#   export PSL1GHT=$PS3DEV
#   cmake -S . -B build-ps3 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/ps3dev.cmake
#
# This selects the compiler only. It does not provide PS3 ports of Luanti's
# third-party dependencies, an Irrlicht device, or a working graphics backend.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT DEFINED ENV{PS3DEV} OR "$ENV{PS3DEV}" STREQUAL "")
	message(FATAL_ERROR "PS3DEV is not set. Install ps3dev and export PS3DEV=/path/to/ps3dev.")
endif()

set(PS3DEV_ROOT "$ENV{PS3DEV}")
if(DEFINED ENV{PSL1GHT} AND NOT "$ENV{PSL1GHT}" STREQUAL "")
	set(PSL1GHT_ROOT "$ENV{PSL1GHT}")
else()
	set(PSL1GHT_ROOT "${PS3DEV_ROOT}")
endif()

find_program(PS3_PPU_CC NAMES ppu-gcc HINTS "${PS3DEV_ROOT}/ppu/bin")
find_program(PS3_PPU_CXX NAMES ppu-g++ HINTS "${PS3DEV_ROOT}/ppu/bin")
find_program(PS3_PPU_AR NAMES ppu-ar HINTS "${PS3DEV_ROOT}/ppu/bin")
find_program(PS3_PPU_RANLIB NAMES ppu-ranlib HINTS "${PS3DEV_ROOT}/ppu/bin")

foreach(tool PS3_PPU_CC PS3_PPU_CXX PS3_PPU_AR PS3_PPU_RANLIB)
	if(NOT DEFINED ${tool} OR "${${tool}}" MATCHES "-NOTFOUND$")
		message(FATAL_ERROR "Missing ${tool}. Check that PS3DEV points to a complete ps3dev installation.")
	endif()
endforeach()

set(CMAKE_C_COMPILER "${PS3_PPU_CC}")
set(CMAKE_CXX_COMPILER "${PS3_PPU_CXX}")
set(CMAKE_AR "${PS3_PPU_AR}" CACHE FILEPATH "PS3 PPU archiver")
set(CMAKE_RANLIB "${PS3_PPU_RANLIB}" CACHE FILEPATH "PS3 PPU ranlib")

# Search target libraries and headers in the PPU SDK and PPU portlibs,
# while keeping host tools (such as Python and code generators) on the host.
set(CMAKE_FIND_ROOT_PATH
	"${PS3DEV_ROOT}/ppu"
	"${PSL1GHT_ROOT}/ppu"
	"${PS3DEV_ROOT}/portlibs/ppu"
)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
