# CMake toolchain file for the Windows build of the port (phase 7): Clang for the MinGW target x86_64-w64-windows-gnu
# (ADR 0019), from llvm-mingw in port/toolchain/windows/Containerfile. Use it with PORT_64BIT=ON:
#
#     port/toolchain/windows/run.sh cmake -S port -B port/build/win-clang-release-64 -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/port/toolchain/windows/x86_64-w64-mingw32.cmake \
#         -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-clang)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-clang++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
# The MinGW target lays out bit-fields as MSVC does by default: a bit-field of another declared type starts a new
# unit. The game's structs need the GCC layout of the N64 build: with the MS layout Gpopmtx and Gsetcolor grow from 8
# to 12 bytes and Gfx from 8 to 16, and the display-list walks skip every other command (seen in a
# replay). port/src/platform/sp.c checks sizeof(Gfx) at build time.
set(CMAKE_C_FLAGS_INIT "-mno-ms-bitfields")
set(CMAKE_CXX_FLAGS_INIT "-mno-ms-bitfields")
# No link time in the programs (the COFF header and the debug directory hold zero), so two builds of one commit give the
# same bytes. A link option and not CMAKE_EXE_LINKER_FLAGS_INIT: port/rt64/build-windows.sh gives those flags itself.
add_link_options(-Wl,--no-insert-timestamp)
set(CMAKE_FIND_ROOT_PATH /opt/llvm-mingw/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# The tests run under Wine (port/toolchain/windows/wine-tests.sh).
set(CMAKE_CROSSCOMPILING_EMULATOR wine)
