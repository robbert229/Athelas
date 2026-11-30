# Toolchain: 64-bit ARM Linux from an x86-64 Linux PC, with clang and lld and an aarch64 root file system for the
# headers and libraries (preset linux-aarch64). XBE_AARCH64_SYSROOT: that folder, for example Fedora's
#   sudo dnf --installroot=<dir> --forcearch=aarch64 --releasever=44 install glibc-devel libstdc++-devel gcc-c++ ...
# or an arm64 container image's root. The program runs under qemu-aarch64-static (QEMU_LD_PREFIX=<dir>) or on the
# ARM machine itself.
if(NOT XBE_AARCH64_SYSROOT AND DEFINED ENV{XBE_AARCH64_SYSROOT})
    set(XBE_AARCH64_SYSROOT $ENV{XBE_AARCH64_SYSROOT})
endif()
if(NOT XBE_AARCH64_SYSROOT OR NOT EXISTS ${XBE_AARCH64_SYSROOT}/usr/include/stdio.h)
    message(FATAL_ERROR "XBE_AARCH64_SYSROOT (\"${XBE_AARCH64_SYSROOT}\") must be an aarch64 root file system with glibc's and libstdc++'s headers")
endif()
# try_compile's projects read this file again, without the cache
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES XBE_AARCH64_SYSROOT)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_SYSROOT ${XBE_AARCH64_SYSROOT})
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_FIND_ROOT_PATH ${XBE_AARCH64_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# SDL's optional parts (X11, Wayland, PipeWire...) are found through pkg-config: the sysroot's .pc files alone
set(ENV{PKG_CONFIG_SYSROOT_DIR} ${XBE_AARCH64_SYSROOT})
set(ENV{PKG_CONFIG_LIBDIR} ${XBE_AARCH64_SYSROOT}/usr/lib64/pkgconfig:${XBE_AARCH64_SYSROOT}/usr/share/pkgconfig)
find_program(XBE_QEMU_AARCH64 qemu-aarch64-static)
if(XBE_QEMU_AARCH64)
    set(CMAKE_CROSSCOMPILING_EMULATOR ${XBE_QEMU_AARCH64};-L;${XBE_AARCH64_SYSROOT})
endif()
