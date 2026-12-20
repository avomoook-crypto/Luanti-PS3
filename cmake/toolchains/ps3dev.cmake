# CMake toolchain file for the PS3DEV / PSL1GHT PPU toolchain.
#
# Usage:
#   export PS3DEV=/path/to/ps3dev
#   export PSL1GHT=$PS3DEV
#   cmake -S . -B build-ps3 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/ps3dev.cmake
#
# This selects the compiler only. It does not provide PS3 ports of Luanti's
# third-party dependencies, an Irrlicht device, or a working graphics backend.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc64)
set(PS3_TARGET TRUE CACHE BOOL "Building for PlayStation 3")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT DEFINED ENV{PS3DEV} OR "$ENV{PS3DEV}" STREQUAL "")
  message(FATAL_ERROR "PS3DEV is not set. Set PS3DEV to the PS3DEV installation root.")
endif()

set(PS3DEV_ROOT "$ENV{PS3DEV}")
if(DEFINED ENV{PSL1GHT} AND NOT "$ENV{PSL1GHT}" STREQUAL "")
  set(PSL1GHT_ROOT "$ENV{PSL1GHT}")
else()
  set(PSL1GHT_ROOT "${PS3DEV_ROOT}")
endif()

# Current PS3DEV releases use the GNU target-prefixed executable names.
find_program(PS3_PPU_CC NAMES powerpc64-ps3-elf-gcc HINTS "${PS3DEV_ROOT}/ppu/bin" NO_DEFAULT_PATH)
find_program(PS3_PPU_CXX NAMES powerpc64-ps3-elf-g++ HINTS "${PS3DEV_ROOT}/ppu/bin" NO_DEFAULT_PATH)
find_program(PS3_PPU_AR NAMES powerpc64-ps3-elf-gcc-ar HINTS "${PS3DEV_ROOT}/ppu/bin" NO_DEFAULT_PATH)
find_program(PS3_PPU_RANLIB NAMES powerpc64-ps3-elf-gcc-ranlib HINTS "${PS3DEV_ROOT}/ppu/bin" NO_DEFAULT_PATH)

foreach(tool PS3_PPU_CC PS3_PPU_CXX PS3_PPU_AR PS3_PPU_RANLIB)
  if(NOT DEFINED ${tool} OR "${${tool}}" MATCHES "-NOTFOUND$")
    message(FATAL_ERROR "Missing ${tool} under ${PS3DEV_ROOT}/ppu/bin. Check the PS3DEV installation.")
  endif()
endforeach()

set(CMAKE_C_COMPILER "${PS3_PPU_CC}")
set(CMAKE_CXX_COMPILER "${PS3_PPU_CXX}")
set(CMAKE_AR "${PS3_PPU_AR}" CACHE FILEPATH "PS3 PPU archiver")
set(CMAKE_RANLIB "${PS3_PPU_RANLIB}" CACHE FILEPATH "PS3 PPU ranlib")

# Match the CPU and section flags used by the maintained PSL1GHT PPU rules.
# These are needed for real executable links; the compiler-only smoke test
# does not exercise any of them.
set(PS3_PPU_MACHDEP "-mcpu=cell -mhard-float -fmodulo-sched -ffunction-sections -fdata-sections")
set(PS3_PPU_PORTLIBS_INCLUDE "-I${PS3DEV_ROOT}/portlibs/ppu/include")
set(PS3_PPU_SDK_INCLUDE "-I${PSL1GHT_ROOT}/ppu/include")
set(PS3_COMPAT_HEADER "${CMAKE_CURRENT_LIST_DIR}/../ps3_compat.h")
if(NOT EXISTS "${PS3_COMPAT_HEADER}")
  message(FATAL_ERROR "Missing PS3 compatibility header: ${PS3_COMPAT_HEADER}")
endif()
set(CMAKE_C_FLAGS_INIT "${PS3_PPU_MACHDEP} -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -D__PS3__ -D__PSL1GHT__ ${PS3_PPU_PORTLIBS_INCLUDE} ${PS3_PPU_SDK_INCLUDE} -include ${PS3_COMPAT_HEADER}")
set(PS3_STD_THREADS_HEADER "${CMAKE_CURRENT_LIST_DIR}/../ps3_std_threads.h")
if(NOT EXISTS "${PS3_STD_THREADS_HEADER}")
  message(FATAL_ERROR "Missing PS3 C++ threading shim: ${PS3_STD_THREADS_HEADER}")
endif()
set(CMAKE_CXX_FLAGS_INIT "${PS3_PPU_MACHDEP} -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -D__PS3__ -D__PSL1GHT__ -D_GLIBCXX11_USE_C99_STDIO ${PS3_PPU_PORTLIBS_INCLUDE} ${PS3_PPU_SDK_INCLUDE} -include ${PS3_COMPAT_HEADER} -include ${PS3_STD_THREADS_HEADER}")


# PSL1GHT applications link against these system libraries after the
# application objects. The dockerized PS3 toolchain may install PSL1GHT's
# import archives under a separate libpsl1ght prefix, so allow the workflow
# to provide the directory containing the verified libsysutil.a archive.
if(DEFINED ENV{PSL1GHT_LIBDIR} AND NOT "$ENV{PSL1GHT_LIBDIR}" STREQUAL "")
  set(PSL1GHT_LIBDIR "$ENV{PSL1GHT_LIBDIR}")
else()
  set(PSL1GHT_LIBDIR "${PSL1GHT_ROOT}/ppu/lib")
endif()
# Diagnostic A/B against the working PS3 Pong application: its stock PSL1GHT
# application link does not pass --gc-sections. Keep function/data sections,
# but temporarily retain every import stub from each library that is pulled.
# Restore --gc-sections only after the per-library import-table check is clean.
set(CMAKE_EXE_LINKER_FLAGS_INIT
  "-L${PSL1GHT_LIBDIR} -L${PSL1GHT_ROOT}/ppu/lib -L${PS3DEV_ROOT}/ppu/lib -L${PS3DEV_ROOT}/portlibs/ppu/lib")
set(CMAKE_CXX_STANDARD_LIBRARIES_INIT
  "-lstdc++ -lpthread -lrsx -lgcm_sys -lsysutil -lio -lnet -lnetctl -lsysmodule -llv2 -lm")
set(CMAKE_C_STANDARD_LIBRARIES_INIT
  "-lpthread -lrsx -lgcm_sys -lsysutil -lio -lnet -lnetctl -lsysmodule -llv2 -lm")

# The PS3 Newlib SDK has neither libdl nor libatomic. CMake's generic Unix
# checks can incorrectly add both: CMAKE_DL_LIBS is inherited from the host,
# and STATIC_LIBRARY try-compiles cannot validate whether -latomic links.
set(CMAKE_DL_LIBS "")
set(HAVE_LINK_ATOMIC FALSE CACHE BOOL "PS3 Newlib has no libatomic" FORCE)

# PSL1GHT's PPU target does not provide pthreads by default. The PS3 build
# workflow installs pthread-emb into the PPU portlibs prefix.
set(THREADS_PREFER_PTHREAD_FLAG FALSE)
set(CMAKE_THREAD_LIBS_INIT "")
set(CMAKE_HAVE_THREADS_LIBRARY TRUE)
set(CMAKE_USE_PTHREADS_INIT TRUE)

set(CMAKE_FIND_ROOT_PATH
  "${PS3DEV_ROOT}/ppu"
  "${PSL1GHT_ROOT}/ppu"
  "${PS3DEV_ROOT}/portlibs/ppu"
)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
