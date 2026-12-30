# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
# Cross-compiling gtty for 64-bit Windows from Linux (experimental):
#
#   packaging/fetch-win-sysroot.py          MSYS2's builds of the libraries
#   packaging/build-win-hamlib.sh           Hamlib, which MSYS2 does not package
#   cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-ucrt64.cmake
#   cmake --build build-win
#   ctest --test-dir build-win              under Wine, when it is installed
#
# The compiler is Debian's and Ubuntu's g++-mingw-w64-ucrt64. WIN_SYSROOT (the
# environment variable, or -DWIN_SYSROOT=) names the libraries' directory, by default
# ~/.cache/gtty/win-sysroot; WIN_CROSS another compiler prefix.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT WIN_SYSROOT)
  if(DEFINED ENV{WIN_SYSROOT})
    set(WIN_SYSROOT "$ENV{WIN_SYSROOT}")
  else()
    set(WIN_SYSROOT "$ENV{HOME}/.cache/gtty/win-sysroot")
  endif()
endif()
if(NOT WIN_CROSS)
  if(DEFINED ENV{WIN_CROSS})
    set(WIN_CROSS "$ENV{WIN_CROSS}")
  else()
    set(WIN_CROSS x86_64-w64-mingw32ucrt-)
  endif()
endif()
set(WIN_SYSROOT "${WIN_SYSROOT}" CACHE PATH "MSYS2 UCRT64 libraries (packaging/fetch-win-sysroot.py)")
set(WIN_CROSS "${WIN_CROSS}" CACHE STRING "Prefix of the cross compiler's programs")
# try_compile() projects read this file again, without the cache
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES WIN_SYSROOT WIN_CROSS)

# The compiler from the PATH, or else from where its packages were unpacked without
# installing them (dpkg -x into ~/.cache/gtty/cross/root).
foreach(tool gcc g++ windres ar ranlib)
  find_program(WIN_CROSS_${tool} ${WIN_CROSS}${tool} HINTS "$ENV{HOME}/.cache/gtty/cross/root/usr/bin")
  if(NOT WIN_CROSS_${tool})
    message(FATAL_ERROR "No ${WIN_CROSS}${tool}: sudo apt install g++-mingw-w64-ucrt64 (see docs/development.md, Windows)")
  endif()
endforeach()
set(CMAKE_C_COMPILER ${WIN_CROSS_gcc})
set(CMAKE_CXX_COMPILER ${WIN_CROSS_g++})
set(CMAKE_RC_COMPILER ${WIN_CROSS_windres})
set(CMAKE_AR ${WIN_CROSS_ar} CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB ${WIN_CROSS_ranlib} CACHE FILEPATH "" FORCE)

set(CMAKE_FIND_ROOT_PATH ${WIN_SYSROOT}/ucrt64)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# pkg-config answers for the sysroot only: its .pc files say prefix=/ucrt64.
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${WIN_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${WIN_SYSROOT}/ucrt64/lib/pkgconfig:${WIN_SYSROOT}/ucrt64/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

# The tests are Windows programs: ctest runs them through Wine, which finds the DLLs
# through WINEPATH (set per test in tests/CMakeLists.txt).
find_program(WINE_EXECUTABLE wine)
if(WINE_EXECUTABLE)
  set(CMAKE_CROSSCOMPILING_EMULATOR ${WINE_EXECUTABLE})
endif()
