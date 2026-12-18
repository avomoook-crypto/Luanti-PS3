# Find SDL2 headers and library.
#
# The PS3 SDL2_PSL1GHT port is built with Autotools and does not install an
# SDL2Config.cmake package, so locate its headers and static library directly.

if(PS3_TARGET)
	find_path(SDL2_INCLUDE_DIR
		NAMES SDL.h
		HINTS "${PS3DEV_ROOT}/portlibs/ppu/include"
		PATH_SUFFIXES SDL2
		NO_DEFAULT_PATH)
	find_library(SDL2_LIBRARY
		NAMES SDL2
		HINTS "${PS3DEV_ROOT}/portlibs/ppu/lib"
		NO_DEFAULT_PATH)
else()
	find_path(SDL2_INCLUDE_DIR NAMES SDL.h PATH_SUFFIXES SDL2)
	find_library(SDL2_LIBRARY NAMES SDL2 SDL2-2.0)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(SDL2
	REQUIRED_VARS SDL2_INCLUDE_DIR SDL2_LIBRARY)

if(SDL2_FOUND)
	set(SDL2_INCLUDE_DIRS "${SDL2_INCLUDE_DIR}")
	set(SDL2_LIBRARIES "${SDL2_LIBRARY}")
endif()

mark_as_advanced(SDL2_INCLUDE_DIR SDL2_LIBRARY)
