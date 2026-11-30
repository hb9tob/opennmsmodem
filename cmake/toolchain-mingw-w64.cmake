# Toolchain file to build opennmsmodem for Windows with MinGW-w64 (the "posix" threading variant, which provides winpthreads).
# Use it on Linux to cross-compile or, with the same variable names, from an MSYS2 shell:
#
#   cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64.cmake
#   cmake --build build-win
#
# OPENNMSMODEM_MINGW_ARCH selects the target: x86_64 (64-bit, the default) or i686 (32-bit). Debian and Ubuntu: mingw-w64 and
# libz-mingw-w64-dev. Fedora: mingw64-gcc, mingw32-gcc, mingw64-zlib-static and mingw32-zlib-static. The test programs are built
# but run only on Windows.

if(NOT OPENNMSMODEM_MINGW_ARCH)
    set(OPENNMSMODEM_MINGW_ARCH x86_64)
endif()
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR ${OPENNMSMODEM_MINGW_ARCH})
set(_triplet ${OPENNMSMODEM_MINGW_ARCH}-w64-mingw32)
find_program(OPENNMSMODEM_MINGW_CC NAMES ${_triplet}-gcc-posix ${_triplet}-gcc REQUIRED)
set(CMAKE_C_COMPILER ${OPENNMSMODEM_MINGW_CC})
find_program(OPENNMSMODEM_MINGW_RC NAMES ${_triplet}-windres)
if(OPENNMSMODEM_MINGW_RC)
    set(CMAKE_RC_COMPILER ${OPENNMSMODEM_MINGW_RC})
endif()
set(CMAKE_FIND_ROOT_PATH /usr/${_triplet} /usr/${_triplet}/sys-root/mingw)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
