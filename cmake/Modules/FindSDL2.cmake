# Find SDL2 headers and library.
#
# The PS3 SDL2_PSL1GHT port is built with Autotools and does not install an
# SDL2Config.cmake package, so locate its headers and static library directly.
# On desktop platforms, prefer SDL2's own CMake config package when available.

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
	find_package(SDL2 CONFIG QUIET NO_MODULE)
	if(TARGET SDL2::SDL2)
		if(NOT SDL2_INCLUDE_DIRS)
			get_target_property(SDL2_INCLUDE_DIRS SDL2::SDL2 INTERFACE_INCLUDE_DIRECTORIES)
		endif()
		set(SDL2_LIBRARIES SDL2::SDL2)
	else()
		find_path(SDL2_INCLUDE_DIR NAMES SDL.h PATH_SUFFIXES SDL2)
		find_library(SDL2_LIBRARY NAMES SDL2 SDL2-2.0)
	endif()
endif()

if(SDL2_INCLUDE_DIR AND NOT SDL2_INCLUDE_DIRS)
	set(SDL2_INCLUDE_DIRS "${SDL2_INCLUDE_DIR}")
endif()
if(SDL2_LIBRARY AND NOT SDL2_LIBRARIES)
	set(SDL2_LIBRARIES "${SDL2_LIBRARY}")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(SDL2
	REQUIRED_VARS SDL2_INCLUDE_DIRS SDL2_LIBRARIES)

mark_as_advanced(SDL2_INCLUDE_DIR SDL2_LIBRARY)
