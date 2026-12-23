# Cross-compiling for 64-bit Windows with mingw-w64 from Linux:
#   cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake
# SDL3, SDL3_mixer (and ENet, for network play) must be installed for mingw-w64, with
# their pkg-config files under ${MINGW_PREFIX}/lib/pkgconfig.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(MINGW_TRIPLET x86_64-w64-mingw32)
if(NOT MINGW_PREFIX)
    set(MINGW_PREFIX /usr/${MINGW_TRIPLET})
endif()

set(CMAKE_C_COMPILER ${MINGW_TRIPLET}-gcc)
set(CMAKE_RC_COMPILER ${MINGW_TRIPLET}-windres)
# More prefixes, such as an ENet built for mingw-w64 elsewhere, can be given with
# -DCMAKE_FIND_ROOT_PATH=dir;... (and their pkg-config files with PKG_CONFIG_PATH_CUSTOM or
# PKG_CONFIG_PATH): they are kept, and the mingw tree added.
list(APPEND CMAKE_FIND_ROOT_PATH ${MINGW_PREFIX})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# pkg-config: the cross wrapper if there is one, else the host one pointed at the mingw tree.
find_program(MINGW_PKG_CONFIG ${MINGW_TRIPLET}-pkg-config)
if(MINGW_PKG_CONFIG)
    set(PKG_CONFIG_EXECUTABLE ${MINGW_PKG_CONFIG} CACHE FILEPATH "")
else()
    set(ENV{PKG_CONFIG_LIBDIR} ${MINGW_PREFIX}/lib/pkgconfig)
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "")
endif()

# Run tests through wine when it is there.
find_program(WINE wine)
if(WINE)
    set(CMAKE_CROSSCOMPILING_EMULATOR ${WINE})
endif()
