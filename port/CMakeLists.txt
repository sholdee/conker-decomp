# The native port's build (port/README.md). It builds the port's own code and tests, and the game program
# `conker` (the game's C, the platform layer and the trap stubs), as 32-bit x86 programs, or as x86-64 programs with
# PORT_64BIT (phase 6).
#
#     cmake -S port -B port/build/gcc-debug -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Debug
#     cmake --build port/build/gcc-debug && ctest --test-dir port/build/gcc-debug
#
# Debug turns on the address and undefined-behavior sanitizers for everything this file builds. With PORT_64BIT, Debug
# has the undefined-behavior sanitizer only.
cmake_minimum_required(VERSION 3.28)
project(conker_port LANGUAGES C)
# port/tools/argorder.py compiles copies of game files with the build's own commands.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# ADR 0005: the first build is a 32-bit little-endian program.
# PORT_64BIT selects the 64-bit build of phase 6 instead (ADR 0021, the layout
# "A-wide"). Give it a build directory of its own. It
# keeps game memory at its N64 address in the low 4 GB. Its code is linked at 0x60000000, below the trap stubs and
# the N64 RAM, so that 32-bit relative offsets reach the data at 0x80800000 (the link options of the program,
# below). The full tier of port/ci.sh builds it with Clang Release and runs its tests.
# The default build does not change.
option(PORT_64BIT "Build the 64-bit x86-64 program of phase 6 (its own build directory)" OFF)
if(PORT_64BIT)
  set(PORT_ARCH -m64)
  add_compile_definitions(PORT_64BIT=1)
else()
  set(PORT_ARCH -m32)
endif()
# The 4 GB window of the macOS layout (phase 7, ADR 0021 "macOS layout"). With
# PORT_WINDOW_H, each fixed range of port/memory.h, the program's code and data, and the addresses of the linker
# scripts sit at H = 0x100100000000 plus their A-wide address, so nothing is below 4 GB. The
# port code adds H where it turns a 32-bit word into a pointer (port_hostPtr). Off by default: every build keeps
# A-wide, with H = 0. Linux 64-bit Clang only. The game's objects go through the high mode of the rewrite (rules R1
# to R5 and R8, below). The game edits of the plan and the data move (rules R6 and R7) come later, so a program built with
# the option can still stop where one of them is missing.
option(PORT_WINDOW_H "Put the 4 GB window at 0x100100000000, the macOS layout (Linux 64-bit Clang only)" OFF)
set(PORT_H 0)
if(PORT_WINDOW_H)
  if(NOT PORT_64BIT OR WIN32 OR APPLE OR NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "PORT_WINDOW_H is for the Linux 64-bit Clang build (PORT_64BIT=ON)")
  endif()
  set(PORT_H 0x100100000000)
  add_compile_definitions(PORT_H=${PORT_H}ull)
endif()
add_compile_options(${PORT_ARCH})
add_link_options(${PORT_ARCH})
# Phase 7: the Windows build, cross-compiled with Clang for the MinGW target x86_64-w64-windows-gnu (ADR 0019) and
# port/toolchain/windows/x86_64-w64-mingw32.cmake. It is the 64-bit strict program only, for now.
# PE has no linker scripts: port/tools/coffsyms.py gives the program the
# assignments of the scripts as assembler symbols, and the sections of the layout headers COFF grouped names. The
# programs are linked statically, so that they need no DLL of the toolchain. The Linux builds do not change.
if(WIN32)
  if(NOT PORT_64BIT OR NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "The Windows build is the 64-bit Clang build (PORT_64BIT=ON, ADR 0019)")
  endif()
  add_link_options(-static)
endif()
# The port's own code has no warnings. The game's C is built without these (its warnings are the census's).
set(PORT_WARNINGS -Wall -Wextra -Wpedantic -Werror)
# ADR 0010: compute as the N64 does. Single-precision SSE maths (not x87), no fused multiply-add, no errno
# from maths (sqrtf is one instruction), and signed overflow that wraps.
add_compile_options(-msse2 -mfpmath=sse -ffp-contract=off -fno-math-errno -fwrapv)
# ADR 0010: Clang must not compute a float operation before the branch that guards it, because
# the operation can raise a flag that the original does not raise. GCC's default -ftrapping-math already forbids
# this. The option reaches every target of this file: the game, the port, the equivalence runner and the tests.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  add_compile_options(-ffp-exception-behavior=maytrap)
endif()

# ADR 0010: a translation unit that includes game or SDK headers aligns 8-byte members to 8 bytes, as the
# N64 does. Such a unit never includes a host-library header with 8-byte members. Link this to each target
# that compiles game code or port code that sees game structs.
add_library(port_game_abi INTERFACE)
target_compile_options(port_game_abi INTERFACE -malign-double)
target_compile_definitions(port_game_abi INTERFACE _LANGUAGE_C F3DEX_GBI_2 _MIPS_SZLONG=32)
target_include_directories(port_game_abi SYSTEM INTERFACE
                           ${CMAKE_CURRENT_SOURCE_DIR}/../conker/include/2.0L
                           ${CMAKE_CURRENT_SOURCE_DIR}/../conker/include/2.0L/PR)
# The 64-bit build: port code that sees game structs takes the game's view of the headers (NATIVE_PORT), so that the
# port edits that keep 32-bit words in place of long (gbi.h: Mtx, Gfx) give it the game's
# layouts. The 32-bit build keeps the platform's view, where long is 32 bits anyway.
if(PORT_64BIT)
  target_compile_definitions(port_game_abi INTERFACE NATIVE_PORT=1)
endif()
# The Windows build: the C library's stdlib.h defines errno as a macro, and the SDK's controller structs have a member
# named errno (PR/os_cont.h). A unit that sees game structs reads no errno of the C library, so the macro stays out.
if(WIN32)
  target_compile_definitions(port_game_abi INTERFACE _CRT_ERRNO_DEFINED)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  # -fwrapv makes signed overflow defined, so the sanitizer must not report it.
  set(PORT_SANITIZE -fsanitize=address,undefined -fno-sanitize=signed-integer-overflow -fno-sanitize-recover=all
                    -fno-omit-frame-pointer)
  if(PORT_64BIT)
    # The x86-64 address sanitizer keeps its shadow from 0x7FFF8000, over the game memory of
    # the low 4 GB, so the 64-bit Debug build has the undefined-behavior sanitizer only. The
    # 32-bit Debug build keeps both.
    set(PORT_SANITIZE -fsanitize=undefined -fno-sanitize=signed-integer-overflow -fno-sanitize-recover=all
                      -fno-omit-frame-pointer)
  endif()
  add_link_options(${PORT_SANITIZE})
endif()

# The port's own code: the warnings above, and the sanitizers of PORT_SANITIZE in Debug.
add_library(port_code INTERFACE)
target_compile_options(port_code INTERFACE ${PORT_WARNINGS} ${PORT_SANITIZE})
# The folders of port/src: a file there includes a header of another folder by its name alone (README.md, "Layout").
set(PORT_SRC_DIRS src/platform src/data src/audio src/picture src/replay src/play)
target_include_directories(port_code INTERFACE include ${PORT_SRC_DIRS})
link_libraries(port_code)

add_library(port STATIC src/platform/buildinfo.c)
target_include_directories(port PUBLIC include)
# The SDK headers select their C declarations with _LANGUAGE_C (IDO defines it); the overlay does too.
target_compile_definitions(port PUBLIC _LANGUAGE_C NATIVE_PORT=1)

# The game program (port/docs/building.md, "The game program").
# The game's C: the census's file set and flags (port/tools/gamebuild.py), less the files that the platform
# replaces (port/replaced.tsv). It is gnu89 with no warnings. In the 32-bit Debug build it has the address sanitizer
# only: the undefined-behavior sanitizer stops at the original code's shifts and unaligned reads. The 64-bit Debug
# build has no sanitizer for game code.
set(GAME_CMAKE ${CMAKE_CURRENT_BINARY_DIR}/game_sources.cmake)
execute_process(COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/gamebuild.py ${GAME_CMAKE} COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/replaced.tsv ${CMAKE_CURRENT_SOURCE_DIR}/gamebuild.tsv
             ${CMAKE_CURRENT_SOURCE_DIR}/nobuiltin.txt ${CMAKE_CURRENT_SOURCE_DIR}/tools/gamebuild.py)
include(${GAME_CMAKE})
add_library(game OBJECT ${GAME_SOURCES})
# ADR 0019: GCC evaluates call arguments from right to left, and IDO and Clang from left to right. Only the Clang
# builds count for the replay gates.
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
  message(NOTICE "conker: GCC build of the game. GCC evaluates call arguments in another order than IDO, so its "
                 "random effects differ from the reference. Only the Clang builds count for the replay gates "
                 "(port/docs/adr/0019-clang-for-replay-gates.md).")
endif()
set_target_properties(game PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game PRIVATE ${GAME_COMMON_OPTIONS} -w)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
# Clang 18 makes two warnings errors even in gnu89. The census gives it the same -Wno-error= switches
# (port/tools/census.py, CLANG_PERMISSIVE); GCC reports them as warnings.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game PRIVATE -Wno-error=incompatible-function-pointer-types -Wno-error=int-conversion)
endif()
# IDO converts a float or a double to an unsigned integer with its own sequence (a value
# of -1 or less gives all ones), and x86 does not. In the Clang builds (the replay builds, ADR 0019) each game object
# goes through port/tools/idorewrite.py: front end to IR, every fptoui becomes a call of port_idoF2U or port_idoD2U
# (port/src/platform/idoconv.c), then the build's own compile of the IR. port/tools/idoconvcheck.py checks the count against
# port/idoconv.txt. The GCC builds (warnings and unit tests only) keep the host's conversion.
# In the 64-bit build the launcher also zero-extends each integer-to-pointer conversion of the
# game from 32 bits (idorewrite.py --zext-pointers), and idoconvcheck.py checks that count against
# port/idoconv.txt (pointer_zexts) when it is given the 64-bit tree.
# Every 64-bit Clang tree builds the table of the game's definitions first: port/tools/gamedefs.py writes it from this
# tree's compile commands before any game object is built.
# PORT_WINDOW_H (the macOS layout) takes the high mode in place of --zext-pointers: rules R1 to R5 and R8
# (port/docs/building.md, "The game program"), with H and the table. Each object gets OBJECT.o.high, and
# idoconvcheck.py checks the sums against the keys window_* of port/idoconv.txt.
# The other 64-bit Clang trees take --zext-pointers with the table: rule R2 at
# direct calls with H = 0, so an i32 argument where the definition takes a pointer, or an i32 size of memcpy, goes with
# its top half 0. Each object gets OBJECT.o.argzext, and idoconvcheck.py checks the sum against call_arg_zexts.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND PORT_64BIT)
  set(GAMEDEFS ${CMAKE_CURRENT_BINARY_DIR}/gamedefs.json)
  add_custom_command(OUTPUT ${GAMEDEFS}
                     COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/gamedefs.py ${CMAKE_CURRENT_BINARY_DIR} ${GAMEDEFS}
                             --depfile ${GAMEDEFS}.d
                     DEPENDS ${GAME_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/tools/gamedefs.py
                             ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py ${CMAKE_CURRENT_BINARY_DIR}/compile_commands.json
                     DEPFILE ${GAMEDEFS}.d
                     COMMENT "The table of the game's definitions (port/tools/gamedefs.py)")
  add_custom_target(gamedefs DEPENDS ${GAMEDEFS})
  add_dependencies(game gamedefs)
  set_property(SOURCE ${GAME_SOURCES} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py
               ${GAMEDEFS})
endif()
set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/../conker/src/libultra/libc/xlitob.c APPEND PROPERTY OBJECT_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/include/xstdio.h)
if(PORT_WINDOW_H)
  set_target_properties(game PROPERTIES C_COMPILER_LAUNCHER
                        "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py;--high-pointers=${PORT_H};--defs=${GAMEDEFS}")
elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND PORT_64BIT)
  set_target_properties(game PROPERTIES C_COMPILER_LAUNCHER
                        "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py;--zext-pointers;--defs=${GAMEDEFS}")
elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  set_target_properties(game PROPERTIES C_COMPILER_LAUNCHER "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py")
  set_property(SOURCE ${GAME_SOURCES} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py)
endif()

# The platform layer. The files that see SDK structs are built with port_game_abi (-malign-double); the host
# side (host.c, rom.c, convert.c, main.c) includes host-library headers and no game header (ADR 0010).
# The reader of the oracle's state list (port/tools/genstate.py): a build output, compiled with the game's headers.
set(STATE_TAB ${CMAKE_CURRENT_BINARY_DIR}/oracle/state_tab.c)
add_custom_command(OUTPUT ${STATE_TAB}
                   COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/oracle
                   COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/genstate.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/oracle/state.us.tsv ${STATE_TAB}
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/oracle/state.us.tsv ${CMAKE_CURRENT_SOURCE_DIR}/tools/genstate.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/oracle/oracle.py ${CMAKE_CURRENT_SOURCE_DIR}/oracle/orc.py
                   VERBATIM)
# mathasm.c calls the game's cosf and sinf (libultra): no builtin, so that no compiler calls the host's sincosf.
# The C versions of hand-written routines: one file for each original .s file (port/CONTRIBUTING.md,
# "Files and style"). A new file joins the game and the equivalence runner without a change here.
file(GLOB PORT_ASM CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/asm/*.c)
# The collision routines and their shared code, which the test of the equivalents also links.
set(PORT_ASM_COLLISION src/asm/proptris.c src/asm/groundquery.c src/asm/propboxquery.c src/asm/propground.c
    src/asm/actorground.c src/asm/rayworld.c src/asm/cylinderinview.c src/asm/shared.c)
set_source_files_properties(src/platform/mathasm.c PROPERTIES COMPILE_OPTIONS "-fno-builtin-cosf;-fno-builtin-sinf")
# Host threads for the rows of one triangle (raster.c, raster_threads.h). A library of its own: it includes the C
# library's thread header, which must not find the SDK's sched.h on the game's include path.
add_library(port_raster_threads STATIC src/picture/raster_threads.c)
add_library(port_platform STATIC src/replay/avout.c src/platform/os.c src/platform/vi.c src/platform/sp.c src/audio/audiomixer.c src/audio/audiomp3.c
            src/picture/picture.c src/replay/picturehash.c src/replay/picturefixed.c src/replay/devreplay.c src/picture/live_rdp.c src/picture/picture_assets.c src/picture/picture_shadow.c src/picture/picture_shadow_assets.c
            src/picture/picture_texture.c src/picture/geometry.c src/picture/raster.c src/picture/raster_mode.c src/platform/pi.c src/platform/cache.c src/replay/oracle.c src/audio/bankrecord.c src/replay/movieversion.c src/platform/bestmodel.c src/data/fillstatics.c src/replay/oracleseq.c src/replay/oracletrace.c src/picture/picture_sprite.c
            src/picture/picture_effect_assets.c
            src/platform/paging.c src/data/convert_audio.c src/platform/cont.c src/platform/cameraturn.c src/platform/heapcheck.c src/platform/mathasm.c src/audio/mixshadow.c src/audio/mixtags.c
            ${PORT_ASM} ${STATE_TAB})
target_link_libraries(port_platform PRIVATE port_game_abi port_raster_threads)
target_include_directories(port_platform SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../conker/include)
target_compile_definitions(port_platform PRIVATE VERSION=VERSION_US)
set_property(SOURCE src/data/convert_audio.c APPEND PROPERTY COMPILE_DEFINITIONS NATIVE_PORT=1)
# The tags of the shadow mix read the synthesizer's voices through the game's own header (src/audio/mixtags.c).
set_property(SOURCE src/audio/mixtags.c APPEND PROPERTY INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/../conker/src/libultra/audio)
# The descriptions of the game's types for the generic byte-order converter (ADR 0013): a unit that includes
# every game header with every type in its DWARF. Files keep the 32-bit layout in both builds.
set(TYPES ${CMAKE_CURRENT_BINARY_DIR}/types)
add_custom_command(OUTPUT ${TYPES}/gametypes.c
                   COMMAND ${CMAKE_COMMAND} -E make_directory ${TYPES}
                   COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/gentypes.py unit ${TYPES}/gametypes.c
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/gentypes.py VERBATIM)
add_library(gametypes OBJECT ${TYPES}/gametypes.c)
set_target_properties(gametypes PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_include_directories(gametypes BEFORE PRIVATE include)
target_include_directories(gametypes SYSTEM PRIVATE ../conker/include ../conker/include/2.0L ../conker/include/2.0L/PR)
target_compile_definitions(gametypes PRIVATE NATIVE_PORT=1 _FINALROM VERSION=VERSION_US F3DEX_GBI_2 _LANGUAGE_C
                          _MIPS_SZLONG=32)
target_compile_options(gametypes PRIVATE -m32 -UPORT_64BIT -malign-double -g -fno-eliminate-unused-debug-types -w)
# The Windows build: the unit stays an i386 ELF object, so that readelf reads it and types_tab.c is the Linux one.
if(WIN32)
  target_compile_options(gametypes PRIVATE --target=i386-pc-linux-gnu)
endif()
add_custom_command(OUTPUT ${TYPES}/types_tab.c
                   COMMAND sh -c "readelf --debug-dump=info --wide $<TARGET_OBJECTS:gametypes> > ${TYPES}/dwarf.txt"
                   COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/gentypes.py table ${TYPES}/dwarf.txt ${TYPES}/types_tab.c
                   DEPENDS gametypes $<TARGET_OBJECTS:gametypes> ${CMAKE_CURRENT_SOURCE_DIR}/tools/gentypes.py VERBATIM)

# The Windows build takes the Win32 forms of the host layer and of the stale picture trap (phase 7).
set(PORT_HOST_OS src/platform/host.c)
set(PORT_STALETRAP_OS src/replay/staletrap.c)
if(WIN32)
  set(PORT_HOST_OS src/platform/host_win32.c)
  set(PORT_STALETRAP_OS src/replay/staletrap_win32.c)
endif()
# PORT_ROM_TABLES (ADR 0025): a release program whose ROM-equal runs come from the player's ROM at start-up.
# port/package/romtables.py fills the map of src/data/romtables.c after the link and sets the runs to zero. The main of
# src/data/romtables_main.c loads them first, then calls the main of main.c, which this option compiles as
# port_romTablesMain. So main.c does not change. Off by default, and off in every gated build: with it off, no program
# changes.
option(PORT_ROM_TABLES "Load the ROM-equal runs of a release program from the ROM at start-up (ADR 0025)" OFF)
set(PORT_ROM_TABLES_SRC)
if(PORT_ROM_TABLES)
  if(NOT PORT_64BIT OR APPLE OR PORT_WINDOW_H)
    message(FATAL_ERROR "PORT_ROM_TABLES is for the 64-bit release programs of Linux and Windows (PORT_64BIT=ON)")
  endif()
  set_property(SOURCE src/platform/main.c APPEND PROPERTY COMPILE_DEFINITIONS main=port_romTablesMain)
  # host_mapFixed stops through the loader's own failure path (romtables.h).
  set_property(SOURCE src/platform/host_win32.c APPEND PROPERTY COMPILE_DEFINITIONS PORT_ROM_TABLES)
  set(PORT_ROM_TABLES_SRC src/data/romtables.c src/data/romtables_fail.c src/data/romtables_main.c)
endif()
add_library(port_host STATIC ${PORT_HOST_OS} ${PORT_ROM_TABLES_SRC} src/data/rom.c src/data/convert.c src/data/inflate.c src/platform/libc.c src/data/typeconv.c src/data/convert_level.c src/data/convert_model.c src/data/convert_anim.c src/data/romdata.c
            ${TYPES}/types_tab.c src/replay/oraclevalue.c src/replay/heaprefusal.c src/replay/audiocalls.c src/replay/stale.c ${PORT_STALETRAP_OS} src/platform/idoconv.c)
if(WIN32)
  target_link_libraries(port_host PRIVATE pathcch)
endif()
# Off by default: the port keeps denormal floats, as the reference that made the recordings does.
# The RT64 frame comparison (port/tools/rt64compare.py, ADR 0020): a replay draws with the software core and also
# sends its graphics tasks and shown frames to the RT64 companion.
option(PORT_RT64_COMPARE "Send replay tasks and shown frames to the RT64 frame comparison" OFF)
option(PORT_RT64_INPROC "Build the 64-bit RT64 game targets with port/rt64/build.sh" OFF)
if(PORT_RT64_INPROC AND (NOT PORT_64BIT OR PORT_RT64_COMPARE))
  message(FATAL_ERROR "In-process RT64 needs its own 64-bit play build")
endif()
if(PORT_RT64_COMPARE)
  set_property(SOURCE src/picture/live_rdp.c src/picture/picture.c APPEND PROPERTY COMPILE_DEFINITIONS PORT_RT64_COMPARE=1)
endif()
option(PORT_FLUSH_DENORMALS "Flush denormal floats to zero (MXCSR FTZ and DAZ), close to the console's FS mode" OFF)
if(PORT_FLUSH_DENORMALS)
  set_property(SOURCE src/platform/host.c APPEND PROPERTY COMPILE_DEFINITIONS PORT_FLUSH_DENORMALS=1)
endif()

# The trap stubs: one for each symbol that game code uses and nothing defines (port/tools/genstubs.py). The
# list, build/.../stubs/stubs.txt, is the progress figure of the port.
set(STUBS ${CMAKE_CURRENT_BINARY_DIR}/stubs)
add_custom_command(OUTPUT ${STUBS}/stubs.c ${STUBS}/stubs.ld ${STUBS}/stubs.txt ${STUBS}/romdata_tab.c
                   COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/genstubs.py ${STUBS} --asm-root ${CMAKE_CURRENT_SOURCE_DIR}/../conker/src
                           $<$<BOOL:${PORT_64BIT}>:--m64> $<$<BOOL:${WIN32}>:--coff>
                           $<$<BOOL:${PORT_WINDOW_H}>:--window-base=${PORT_H}>
                           --rom-data ${CMAKE_CURRENT_SOURCE_DIR}/../conker
                           --layout ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld
                           --layout ${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld
                           --layout ${CMAKE_CURRENT_SOURCE_DIR}/../conker/assetsyms.us.txt
                           --lib $<TARGET_FILE:port_platform> --lib $<TARGET_FILE:port_host>
                           "$<TARGET_OBJECTS:game>"
                   DEPENDS game port_platform port_host $<TARGET_OBJECTS:game> ${CMAKE_CURRENT_SOURCE_DIR}/tools/genstubs.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/tools/romdata.py ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld
                           ${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld
                           ${CMAKE_CURRENT_SOURCE_DIR}/../conker/conker.us.yaml
                           ${CMAKE_CURRENT_SOURCE_DIR}/../conker/symbol_addrs.us.txt
                   COMMAND_EXPAND_LISTS VERBATIM)
add_executable(conker src/platform/main.c ${STUBS}/stubs.c ${STUBS}/romdata_tab.c $<TARGET_OBJECTS:game>)
target_link_options(conker PRIVATE -Wl,-Map=conker.map)
if(WIN32)
  # The other game programs take the sources of conker, so each has this manifest. conker-play names it again, because
  # it takes compiled objects. It is not a source of CMake's language RC, because that would pass the C options to
  # windres.
  set(PORT_MANIFEST ${CMAKE_CURRENT_BINARY_DIR}/win32-manifest.o)
  add_custom_command(OUTPUT ${PORT_MANIFEST}
                     COMMAND ${CMAKE_RC_COMPILER} win32.rc ${PORT_MANIFEST}
                     WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/src/platform
                     DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/win32.rc ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/win32.manifest
                     VERBATIM)
  target_sources(conker PRIVATE ${PORT_MANIFEST})
  # conker-play.exe opens the game's window, so its resources add the program icon (src/play/win32-play.rc,
  # port/front/window_icon.h). conker.exe opens no window and keeps the manifest alone.
  set(PORT_PLAY_RESOURCES ${CMAKE_CURRENT_BINARY_DIR}/win32-play.o)
  add_custom_command(OUTPUT ${PORT_PLAY_RESOURCES}
                     COMMAND ${CMAKE_RC_COMPILER} win32-play.rc ${PORT_PLAY_RESOURCES}
                     WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/src/play
                     DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/play/win32-play.rc ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/win32.manifest
                             ${CMAKE_CURRENT_SOURCE_DIR}/package/icon/Sloprano64.ico
                     VERBATIM)
endif()
set_source_files_properties(${STUBS}/stubs.c PROPERTIES COMPILE_OPTIONS "-w")
if(WIN32)
  target_link_libraries(conker PRIVATE "$<LINK_GROUP:RESCAN,port_platform,port_host>" m)
else()
  target_link_libraries(conker PRIVATE "$<LINK_GROUP:RESCAN,port_platform,port_host>" pthread m)
endif()
# The two linker scripts only assign symbols, so the linker adds them to its default script. The program is
# not position-independent: the addresses of src/data/layout.ld and of the trap stubs are absolute.
# conker/assetsyms.us.txt gives the asset id symbols their US values (tools/assetids.py writes it).
set(ASSETSYMS ${CMAKE_CURRENT_SOURCE_DIR}/../conker/assetsyms.us.txt)
# The game's data (and all read-only data) is linked from 0x80800000, just above the N64 RAM: its addresses
# then have the top byte 0x80 of a KSEG0 address, as on the N64 (ADR 0012).
# src/data/banklayout.ld places the five sections of port/include/port/banklayout.h in order.
# src/data/bloodlayout.ld places the nine tables of port/include/port/bloodlayout.h in order, after .rodata.
# It also sets port_gBloodProfileBlock, which genstubs reads from it (--layout) so that it gets no stub.
# The 64-bit build (PORT_64BIT, ADR 0021) adds three things. Its code is
# position-independent (the compiler's default), with 32-bit relative offsets only, so the code must lie within
# 2 GB of the data: -Ttext-segment puts it at 0x60000000, below the trap stubs at 0x70000000. --no-relax keeps the
# GOT loads that the linker cannot turn into relative addresses. The start files crtbegin.o and crtend.o of a
# position-dependent program address .tm_clone_table with 32-bit absolute relocations, which cannot reach data
# above 2 GB, so the link takes the position-independent crtbeginS.o and crtendS.o under those names (-B).
set(PORT_LOW_LINK -no-pie -Wl,-Trodata-segment=0x80800000)
# The Windows build (phase 7): a PE image is one range from its base, so the whole program, code and data, is linked
# at 0x80800000, with no dynamic base. Its data then has the top byte 0x80, and every fixed range of port/memory.h
# is within 2 GB of its code. host_win32.c stops at start if Windows loads it elsewhere. No brk heap: the fixed ranges
# must be free when main maps them (unmeasured on Windows).
set(PORT_IMAGE_BASE 0x80800000)
if(WIN32)
  set(PORT_LOW_LINK -Wl,--image-base=${PORT_IMAGE_BASE} -Wl,--disable-dynamicbase -Wl,--disable-high-entropy-va)
  set_property(SOURCE src/platform/host_win32.c APPEND PROPERTY COMPILE_DEFINITIONS PORT_IMAGE_BASE=${PORT_IMAGE_BASE})
elseif(PORT_64BIT)
  set(CRT64 ${CMAKE_CURRENT_BINARY_DIR}/crt64)
  file(MAKE_DIRECTORY ${CRT64})
  foreach(crt crtbegin crtend)
    execute_process(COMMAND ${CMAKE_C_COMPILER} -m64 -print-file-name=${crt}S.o OUTPUT_VARIABLE crt_path
                    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT IS_ABSOLUTE "${crt_path}" OR NOT EXISTS "${crt_path}")
      message(FATAL_ERROR "PORT_64BIT: the compiler has no ${crt}S.o (${crt_path})")
    endif()
    file(CREATE_LINK ${crt_path} ${CRT64}/${crt}.o SYMBOLIC)
  endforeach()
  list(APPEND PORT_LOW_LINK -Wl,-Ttext-segment=0x60000000 -Wl,--no-relax -B${CRT64}/)
  # The section .port_brk_floor (host.c) starts at PORT_BRK_FLOOR (port/memory.h), above every fixed range. The
  # kernel starts the brk heap after the program's highest section, so no allocation, before main or after it, can
  # take a fixed range.
  list(APPEND PORT_LOW_LINK -Wl,--section-start=.port_brk_floor=0xC0000000)
  # PORT_WINDOW_H: the same link at H. The brk floor goes above the window (H + 7 GB), so that no malloc pointer is in
  # it.
  if(PORT_WINDOW_H)
    math(EXPR text_at "${PORT_H} + 0x60000000" OUTPUT_FORMAT HEXADECIMAL)
    math(EXPR data_at "${PORT_H} + 0x80800000" OUTPUT_FORMAT HEXADECIMAL)
    math(EXPR brk_at "${PORT_H} + 0x1C0000000" OUTPUT_FORMAT HEXADECIMAL)
    set(PORT_LOW_LINK -no-pie -Wl,-Trodata-segment=${data_at} -Wl,-Ttext-segment=${text_at} -Wl,--no-relax -B${CRT64}/
        -Wl,--section-start=.port_brk_floor=${brk_at})
  endif()
endif()
set(PORT_SECTION_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/src/data/banklayout.ld ${CMAKE_CURRENT_SOURCE_DIR}/src/data/savelayout.ld
    ${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld)
if(WIN32)
  # The symbol assignments of src/data/layout.ld, the asset ids and src/data/bloodlayout.ld (genstubs.py --coff puts those of
  # stubs.ld into stubs.c). Two of src/data/layout.ld and the one of src/data/bloodlayout.ld are relative to a symbol, so the
  # program is linked twice: conker_layout takes 0 for them, and conker their values in conker_layout
  # (port/tools/coffsyms.py). A check after the link compares them and the layout rules of the scripts.
  set(PORT_SYMBOL_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld ${ASSETSYMS} ${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld)
  add_custom_command(OUTPUT ${STUBS}/layout_first.c
                     COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py write ${STUBS}/layout_first.c
                             ${PORT_SYMBOL_SCRIPTS}
                     DEPENDS ${PORT_SYMBOL_SCRIPTS} ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py VERBATIM)
  target_link_options(conker PRIVATE ${PORT_LOW_LINK})
  # The game's objects: the sections that the linker scripts place get COFF grouped names, in the scripts' order.
  get_target_property(game_launcher game C_COMPILER_LAUNCHER)
  set_target_properties(game PROPERTIES C_COMPILER_LAUNCHER
                        "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py;run;${PORT_SECTION_SCRIPTS};--;${game_launcher}")
  set_property(SOURCE ${GAME_SOURCES} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py
               ${PORT_SECTION_SCRIPTS})
else()
# PORT_WINDOW_H: the program links a copy of src/data/layout.ld with H added to its addresses (port/tools/windowld.py).
set(PORT_LAYOUT_LD ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld)
if(PORT_WINDOW_H)
  set(PORT_LAYOUT_LD ${STUBS}/layout_window.ld)
  add_custom_command(OUTPUT ${PORT_LAYOUT_LD}
                     COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/windowld.py ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld
                             ${PORT_LAYOUT_LD} --base ${PORT_H}
                     DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/data/layout.ld ${CMAKE_CURRENT_SOURCE_DIR}/tools/windowld.py VERBATIM)
  add_custom_target(layout_window DEPENDS ${PORT_LAYOUT_LD})
  add_dependencies(conker layout_window)
endif()
target_link_options(conker PRIVATE ${PORT_LOW_LINK} ${PORT_LAYOUT_LD} ${ASSETSYMS} ${STUBS}/stubs.ld
                    -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/data/banklayout.ld -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/data/savelayout.ld
                    -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld)
set_target_properties(conker PROPERTIES LINK_DEPENDS "${PORT_LAYOUT_LD};${STUBS}/stubs.ld;${CMAKE_CURRENT_SOURCE_DIR}/src/data/banklayout.ld;${CMAKE_CURRENT_SOURCE_DIR}/src/data/savelayout.ld;${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld")
endif()

# In the 64-bit build, test_picture, test_shadow_assets and test_audiomixer keep addresses of their own globals in
# 32-bit words, as the game does (the GBI macros, osVirtualToPhysical, picture_shadow_assets.c, sp.c). They are
# linked as the program is (ADR 0012), so their globals are below 4 GB and the words hold them whole. In a tree of
# PORT_WINDOW_H the globals are in the 4 GB window, and the words hold their offset in it.
if(PORT_64BIT)
  set(PORT_TEST_LOW_LINK ${PORT_LOW_LINK})
endif()

# src/replay/oracle.c compares the results of these functions with the recording's VALUE records. They are wrapped by
# the link, so the game source does not change. Each has no caller in its own file, so every call reaches the
# wrapper (port/oracle/README.md, "VALUE records in the port").
target_link_options(conker PRIVATE -Wl,--wrap=func_151EFE88,--wrap=sprite_drawLevelSprites)
target_link_options(conker PRIVATE -Wl,--wrap=mp3_getPlayState,--wrap=sound_isSoundPlaying,--wrap=audio_getSeqState
                    -Wl,--wrap=audio_getChannelFade,--wrap=func_10008B2C)
# Audio timing uses the scheduler client, the audio dispatch, the first synth client and entry to MP3 startup.
target_link_options(conker PRIVATE -Wl,--wrap=sched_addClient,--wrap=n_alAudioFrame,--wrap=mp3_playStream
                    -Wl,--wrap=n_alSynAddSndPlayer
                    -Wl,--wrap=music_startLevelMusic,--wrap=audio_setOutputMode,--wrap=audio_playSound)
# The sequencer calls of src/replay/oracleseq.c. None has a caller in its own file except the ones that the clock
# observer skips (port/oracle/av-observer/clock.inc).
target_link_options(conker PRIVATE -Wl,--wrap=audio_playSeqIfStopped,--wrap=audio_setChannelNoteMesg,--wrap=audio_muteChannel,--wrap=audio_unmuteChannel,--wrap=audio_fadeChannelVolume,--wrap=func_100086FC,--wrap=audio_setChannelPan,--wrap=audio_fadeChannelsVolume,--wrap=audio_setChannelFade,--wrap=audio_setChannelsFade,--wrap=audio_setChannelsEnabled,--wrap=audio_setChannelMask,--wrap=audio_setChannelsFxBus,--wrap=audio_setSeqFxParam,--wrap=audio_setSeqFxMix,--wrap=audio_findSeqLoopMarkers,--wrap=audio_jumpToSeqMarker,--wrap=audio_playSequence,--wrap=audio_setSeqVolume,--wrap=audio_stopSeq,--wrap=audio_pauseSeq)

target_link_options(conker PRIVATE -Wl,--wrap=port_postEvent,--wrap=osViSwapBuffer,--wrap=boot_clearFramebuffers,--wrap=osViBlack,--wrap=osViSetMode,--wrap=osAiSetNextBuffer,--wrap=game_clearBss)

# Read the extents of the shadow producer's private lists and viewport.
target_link_options(conker PRIVATE -Wl,--wrap=shadow_drawRealTime)
# Identify private effect lists at their native draw calls.
target_link_options(conker PRIVATE -Wl,--wrap=screen_drawIris,--wrap=effect_drawQuadFx,--wrap=effect_drawFadeBurst
                    -Wl,--wrap=particle_drawSpinDebris,--wrap=model_drawActorQuad,--wrap=particle_drawPuffQuad
                    -Wl,--wrap=effect_drawObjectGroup,--wrap=hud_drawOverlay,--wrap=actor_drawEliminatedSquare)
# Identify the private HUD projection at either of its matrix builders.
target_link_options(conker PRIVATE -Wl,--wrap=hud_drawModeOverlay,--wrap=guPerspective,--wrap=func_151EF954)
# The long picture check (src/replay/picturefixed.c): while PORT_PICTURE_HASH is on, a new player
# marker gets a fixed bobPhase at both widths. The calls inside objectlist.c skip the wrapper (--wrap changes only
# undefined references), but none of them creates a player marker: its only creation is in playermarker.c.
target_link_options(conker PRIVATE -Wl,--wrap=effect_newObject)
# The launcher's setting "Invert camera left/right" (src/platform/cameraturn.c).
target_link_options(conker PRIVATE -Wl,--wrap=camera_updateManualOrbit)

# The Windows build's first link (see PORT_SYMBOL_SCRIPTS): the same sources and link properties as conker, with 0
# for the relative assignments. Apply later changes to conker's link options to it too.
if(WIN32)
  get_target_property(game_program conker SOURCES)
  add_executable(conker_layout ${game_program} ${STUBS}/layout_first.c)
  foreach(prop LINK_LIBRARIES LINK_OPTIONS)
    get_target_property(value conker ${prop})
    set_property(TARGET conker_layout PROPERTY ${prop} "${value}")
  endforeach()
  add_custom_command(OUTPUT ${STUBS}/layout.c
                     COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py write ${STUBS}/layout.c
                             ${PORT_SYMBOL_SCRIPTS} --from $<TARGET_FILE:conker_layout>
                     DEPENDS conker_layout $<TARGET_FILE:conker_layout> ${PORT_SYMBOL_SCRIPTS}
                             ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py VERBATIM)
  target_sources(conker PRIVATE ${STUBS}/layout.c)
  add_custom_command(TARGET conker POST_BUILD
                     COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py check $<TARGET_FILE:conker>
                             ${PORT_SYMBOL_SCRIPTS} VERBATIM)
endif()

# Link the RT64 play versions of the picture walker and camera slots directly. The strict copies stay in
# the platform archive. Both programs share the game objects and link options.
# Windows has conker-play only, without the pipe sender and the test programs (phase 7).
if(NOT PORT_RT64_COMPARE)
  get_target_property(game_program conker SOURCES)
  if(WIN32)
    list(REMOVE_ITEM game_program ${STUBS}/layout.c) # conker's own layout
  else()
    add_library(play_rdp OBJECT src/picture/live_rdp.c src/picture/picture.c)
    target_link_libraries(play_rdp PRIVATE port_game_abi)
    target_include_directories(play_rdp SYSTEM PRIVATE ../conker/include)
    target_compile_definitions(play_rdp PRIVATE VERSION=VERSION_US PORT_RT64_PLAY=1)
    add_executable(conker-rt64 ${game_program} $<TARGET_OBJECTS:play_rdp>)
  endif()
  # This copies the current link properties once. Apply later changes to conker's link options,
  # compile definitions or include paths to conker-rt64 too.
  function(link_game target)
    foreach(prop LINK_LIBRARIES LINK_OPTIONS LINK_DEPENDS)
      get_target_property(value conker ${prop})
      if(value) # Windows has no linker scripts in LINK_DEPENDS.
        list(REMOVE_ITEM value "-Wl,-Map=conker.map")
        set_property(TARGET ${target} PROPERTY ${prop} "${value}")
      endif()
    endforeach()
  endfunction()
  if(NOT WIN32)
    link_game(conker-rt64)
  endif()
  # Match gfxtask.c's OSScTask stride. PR/sched.h adds two timing
  # fields to each task when _FINALROM is absent.
  set_property(SOURCE src/play/play_side.c tests/test_play_side.c tests/point_cases.c tests/test_draw_census.c tests/test_widescreen_views.c
               APPEND PROPERTY COMPILE_DEFINITIONS _FINALROM)
  # Only the in-process play program and its GPU-free tests see these
  # wrappers. The strict programs and both comparison paths stay separate.
  function(add_side_list target)
    target_sources(${target} PRIVATE src/play/play_side.c src/play/play_ranges.c src/play/play_groups.c src/play/play_sprites.c
                   src/play/play_points.c src/play/play_slides.c src/picture/picture_assets.c src/picture/picture_effect_assets.c src/play/draw_census.c)
    target_compile_definitions(${target} PRIVATE PORT_RT64_FEATURES=1)
    target_link_options(${target} PRIVATE
        -Wl,--wrap=osSendMesg,--wrap=osSpTaskStartGo,--wrap=heap_alloc,--wrap=allocate_memory
        -Wl,--wrap=game_loadLevel,--wrap=camera_initViews,--wrap=camera_buildViewMatrix,--wrap=view_allocViews
        -Wl,--wrap=actor_alloc,--wrap=actor_clearSlot,--wrap=actor_swapSlots
        -Wl,--wrap=camera_reset,--wrap=camera_resetView
        -Wl,--wrap=model_queueReflection,--wrap=model_queueWaterReflections
        -Wl,--wrap=actor_respawn,--wrap=player_moveToSpawn,--wrap=script_actorCommand
        -Wl,--wrap=actor_resetBonePool,--wrap=anim_buildBoneMatrices,--wrap=actor_emitModel
        -Wl,--wrap=rope_drawEffect,--wrap=rope_drawLine
        -Wl,--wrap=particle_drawQuadParticle,--wrap=particle_drawQuadSprite
        -Wl,--wrap=particle_drawStreakParticle,--wrap=effect_drawQuadEffect,--wrap=beam_drawTracer
        -Wl,--wrap=effect_drawEffectObj)
  endfunction()
  # RT64 packets contain linked game addresses. Keep the new wrappers'
  # unwind data out of the Release image so .data stays on the same page.
  set_property(SOURCE src/play/widescreen_hud.c APPEND PROPERTY COMPILE_OPTIONS
               "$<$<CONFIG:Release>:-fno-asynchronous-unwind-tables>")
  function(add_widescreen_views target)
    target_sources(${target} PRIVATE src/play/widescreen_views.c src/play/widescreen_math.c src/play/widescreen_capacity.c
                   src/play/widescreen_hud.c)
    target_compile_definitions(${target} PRIVATE PORT_WIDE_VIEWS=1)
    target_link_options(${target} PRIVATE
        -Wl,--wrap=gfx_allocDisplayLists,--wrap=heap_free,--wrap=cutscene_sendGfxTask
        -Wl,--wrap=hud_drawMain,--wrap=hud_drawSprite,--wrap=mp_update
        -Wl,--wrap=text_drawQueue,--wrap=text_drawBox,--wrap=text_drawString,--wrap=text_drawFixedString
        -Wl,--wrap=sprite_drawImage,--wrap=sprite_drawWorld,--wrap=sprite_drawScreenSprite,--wrap=sprite_project
        -Wl,--wrap=particle_drawSpriteParticle,--wrap=math_projectToScreen
        -Wl,--wrap=screen_drawLetterbox,--wrap=screen_drawImage,--wrap=screen_drawFrameEcho
        -Wl,--wrap=screen_drawOverlay,--wrap=screen_drawTintByType,--wrap=flare_drawAll
        -Wl,--wrap=sprite_drawScreen,--wrap=screen_drawViewFlash
        -Wl,--wrap=guPerspectiveF,--wrap=view_buildFrustumPlanes,--wrap=view_setFrustumSlopes
        -Wl,--wrap=env_drawSky,--wrap=port_pictureAssetBytes)
  endfunction()
  # The modern controls: the look record of play_look.h, only in the programs that own the game's window.
  # Each feature has its own file and its own line of wrapped names.
  set(LOOK_SOURCES src/play/play_look.c src/play/play_freecam.c src/play/play_aim.c src/play/play_reticle.c)
  set_property(SOURCE ${LOOK_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
               "$<$<CONFIG:Release>:-fno-asynchronous-unwind-tables>")
  function(add_look target)
    target_sources(${target} PRIVATE ${LOOK_SOURCES})
    target_link_options(${target} PRIVATE
        -Wl,--wrap=osContGetReadData,--wrap=level_runHook,--wrap=camera_updateAll,--wrap=camera_processMessages
        # play_freecam.c
        -Wl,--wrap=camera_updateFollow,--wrap=camera_easeHeight,--wrap=camera_collide,--wrap=zone_updateActor
        # play_aim.c
        -Wl,--wrap=camera_enterAim,--wrap=camera_updateAim,--wrap=sight_startPlayerEffects
        -Wl,--wrap=view_recordFovChange,--wrap=actor_updateAll,--wrap=math_getActorAim
        # play_reticle.c
        -Wl,--wrap=gfx_updateObjectShadows,--wrap=screen_drawViewFade)
  endfunction()
  # Build the legacy pipe sender with the default build or by name.
  # The programs with src/picture/need_only.h compile each file that uses PortRaster again, with the rows without the
  # color (raster.h: PortRaster has one more member). In port_platform, so in conker, these files hold no such rows.
  # Each of these programs also needs the two wraps, for the CPU's clear and grey screen of a framebuffer.
  set(need_only_sources src/picture/raster.c src/picture/raster_mode.c src/picture/picture_sprite.c
      src/picture/picture_redraw.c src/play/play_window.c)
  set(need_only_wraps -Wl,--wrap=port_staleWritten,--wrap=colourfb_toGreyscale,--wrap=colourfb_drawScreenEffects)
  # Only rt64/build.sh requests the in-process game. No GPU dependency of conker.
  if(PORT_RT64_INPROC)
    function(add_play_game target)
      add_executable(${target} EXCLUDE_FROM_ALL ${game_program} src/picture/live_rdp.c src/picture/picture.c src/platform/vi.c
                     ${need_only_sources})
      link_game(${target})
      target_compile_definitions(${target} PRIVATE VERSION=VERSION_US PORT_RT64_PLAY=1
                                 PORT_RT64_COMPARE=1 PORT_RT64_INPROC=1 PORT_NEED_ONLY=1)
      target_include_directories(${target} SYSTEM PRIVATE ../conker/include)
      target_link_libraries(${target} PRIVATE port_game_abi)
      target_link_options(${target} PRIVATE -Wl,--wrap=host_exit ${need_only_wraps})
    endfunction()
    if(WIN32)
      # conker-play needs the two links of conker (PORT_SYMBOL_SCRIPTS). Both take the objects of conker-play-layout.
      # src/play/gpu_win32.c loads conker-gpu.dll at run time, after main reserved the fixed addresses.
      add_play_game(conker-play-layout)
      # The layout program takes the resources of conker-play (the manifest and the program icon) in place of the
      # manifest of conker, so that both images end at the same address: coffsyms.py gives conker-play the _end of
      # the layout program and checks it.
      get_target_property(layout_sources conker-play-layout SOURCES)
      list(LENGTH layout_sources before)
      list(REMOVE_ITEM layout_sources ${PORT_MANIFEST})
      list(LENGTH layout_sources after)
      math(EXPR want "${before} - 1")
      if(NOT after EQUAL want)
        message(FATAL_ERROR "conker-play-layout: the sources of conker do not hold the manifest ${PORT_MANIFEST}")
      endif()
      set_property(TARGET conker-play-layout PROPERTY SOURCES ${layout_sources} ${PORT_PLAY_RESOURCES})
      target_sources(conker-play-layout PRIVATE src/play/gpu_win32.c src/play/play_graphics.c ${STUBS}/layout_first.c)
      add_side_list(conker-play-layout)
      add_widescreen_views(conker-play-layout)
      add_look(conker-play-layout)
      include(rt64/interface.cmake)
      conker_gpu_interface(conker-play-layout)
      add_custom_command(OUTPUT ${STUBS}/layout_play.c
                         COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py write ${STUBS}/layout_play.c
                                 ${PORT_SYMBOL_SCRIPTS} --from $<TARGET_FILE:conker-play-layout>
                         DEPENDS conker-play-layout $<TARGET_FILE:conker-play-layout> ${PORT_SYMBOL_SCRIPTS}
                                 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py VERBATIM)
      add_executable(conker-play EXCLUDE_FROM_ALL ${STUBS}/layout_play.c ${PORT_PLAY_RESOURCES}
                     $<TARGET_OBJECTS:game>
                     $<FILTER:$<TARGET_OBJECTS:conker-play-layout>,EXCLUDE,layout_first>)
      foreach(prop LINK_LIBRARIES LINK_OPTIONS)
        get_target_property(value conker-play-layout ${prop})
        set_property(TARGET conker-play PROPERTY ${prop} "${value}")
      endforeach()
      if(PORT_ROM_TABLES)
        # package/romtables.py reads the symbols of a PE program from its lld map (ADR 0025). link_game leaves out the
        # map of conker, so a release conker-play.exe names its own.
        target_link_options(conker-play PRIVATE -Wl,-Map=conker-play.map)
      endif()
      add_custom_command(TARGET conker-play POST_BUILD
                         COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/coffsyms.py check $<TARGET_FILE:conker-play>
                                 ${PORT_SYMBOL_SCRIPTS} VERBATIM)
    else()
      foreach(target conker-play conker-play-check conker-play-probe)
        add_play_game(${target})
        target_link_libraries(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/build/rt64/libconker-gpu.so)
        target_link_options(${target} PRIVATE -Wl,--allow-shlib-undefined)
        set_target_properties(${target} PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN/..")
      endforeach()
      target_sources(conker-play-probe PRIVATE tests/interpolation_play.c)
      target_link_options(conker-play-probe PRIVATE -Wl,--wrap=port_beforeRecv,--wrap=port_afterRecv)
      add_play_game(test_side_replay)
      add_play_game(test_wide_capacity)
      # The shared machine cap counts processes whose names start with conker.
      set_target_properties(test_wide_capacity PROPERTIES OUTPUT_NAME conker-wide-capacity)
      target_sources(test_wide_capacity PRIVATE tests/wide_capacity.c)
      target_compile_definitions(test_wide_capacity PRIVATE PORT_WIDE_CAPACITY_TEST=1)
      target_sources(test_side_replay PRIVATE tests/side_replay.c src/replay/avout.c)
      target_compile_definitions(test_side_replay PRIVATE PORT_READ_PROBES=1)
      # ADRs 0023 and 0024. Only free play and native movies accept graphics options.
      foreach(target conker-play conker-play-probe test_side_replay test_wide_capacity)
        add_side_list(${target})
        add_widescreen_views(${target})
        add_look(${target})
        target_sources(${target} PRIVATE src/play/play_graphics.c)
      endforeach()
      # The scripted look input (tests/look_script.c), only in this test program. A script leaves the recording, so the
      # strict compare lets its differences pass there.
      target_sources(test_side_replay PRIVATE tests/look_script.c tests/aim_log.c)
      target_compile_definitions(test_side_replay PRIVATE PORT_LOOK_SCRIPT=1)
      target_link_options(test_side_replay PRIVATE -Wl,--wrap=ovalue_read,--wrap=ovalue_endFrame
                          -Wl,--wrap=ostale_read,--wrap=ostale_endFrame,--wrap=port_lookScriptFrame
                          -Wl,--wrap=host_alloc)
    endif()
  endif()

  # The same observers on the strict platform archive and the play walker. Neither
  # the regular game nor ordinary play contains these observers.
  if(NOT WIN32)
    add_executable(conker-reads EXCLUDE_FROM_ALL ${game_program})
    link_game(conker-reads)
    add_library(read_probes OBJECT EXCLUDE_FROM_ALL tests/rt64_reads.c src/replay/avout.c)
    target_link_libraries(read_probes PRIVATE port_game_abi)
    target_include_directories(read_probes SYSTEM PRIVATE ../conker/include)
    target_compile_definitions(read_probes PRIVATE VERSION=VERSION_US PORT_READ_PROBES=1)
    foreach(target conker-reads conker-play-check conker-play-probe)
      if(TARGET ${target})
        target_sources(${target} PRIVATE $<TARGET_OBJECTS:read_probes>)
        target_link_options(${target} PRIVATE
            -Wl,--wrap=port_pictureTask,--wrap=port_liveVI,--wrap=port_textureLoad
            -Wl,--wrap=flare_sampleDepths,--wrap=flare_sampleGlowDepths,--wrap=flare_runProbes
            -Wl,--wrap=camera_updateOcclusion,--wrap=view_projectPoint,--wrap=screen_blurImage
            -Wl,--wrap=colourfb_drawScreenEffects,--wrap=sight_drawLens,--wrap=screen_drawMosaic,--wrap=particle_drawGreyscaleScreen)
      endif()
    endforeach()
  endif()
endif()

enable_testing()

if(NOT WIN32)
  add_executable(test_play_graphics tests/test_play_graphics.c src/play/play_graphics.c)
  target_link_libraries(test_play_graphics PRIVATE port_host)
  add_test(NAME play_graphics COMMAND python3 -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/play_graphics_check.py
           $<TARGET_FILE:test_play_graphics>)
  if(NOT PORT_RT64_COMPARE)
    add_test(NAME strict_graphics COMMAND python3 -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/strict_graphics.py
             $<TARGET_FILE:conker>)

    # Run the actual game wrappers and flat-list producer against a test
    # receiver. This also exercises the game layouts in 32-bit CI.
    set(side_program ${game_program})
    list(REMOVE_ITEM side_program src/platform/main.c)
    foreach(target test_play_side test_play_surfaces test_play_cpuwrite test_play_need test_draw_census
                   test_widescreen_views test_play_reticle_scene)
      add_executable(${target} tests/${target}.c ${side_program} src/picture/live_rdp.c src/picture/picture.c
                     ${need_only_sources})
      link_game(${target})
      add_side_list(${target})
      target_compile_definitions(${target} PRIVATE VERSION=VERSION_US PORT_RT64_PLAY=1
                                 PORT_RT64_COMPARE=1 PORT_RT64_INPROC=1 PORT_NEED_ONLY=1)
      # The guard: each redraw must leave the depth, the coverage and the registers of the first draw (need_only.h).
      target_compile_definitions(${target} PRIVATE PORT_NEED_GUARD=1)
      target_link_options(${target} PRIVATE ${need_only_wraps})
      target_include_directories(${target} SYSTEM PRIVATE ../conker/include)
      target_link_libraries(${target} PRIVATE port_game_abi)
    endforeach()
    add_widescreen_views(test_widescreen_views)
    add_widescreen_views(test_play_surfaces)
    add_widescreen_views(test_play_reticle_scene)
    add_look(test_play_reticle_scene)
    target_sources(test_widescreen_views PRIVATE tests/widescreen_hud_cases.c)
    # Feed synthetic Gfx through the actual play wrappers, including nested calls.
    foreach(emitter text_drawQueue text_drawString text_drawBox sprite_project sprite_drawWorld
                    sprite_drawScreenSprite particle_drawSpriteParticle math_projectToScreen)
      target_compile_definitions(test_widescreen_views PRIVATE __real_${emitter}=fixture_${emitter})
    endforeach()
    target_link_options(test_widescreen_views PRIVATE
        -Wl,--wrap=texture_getAddress,--wrap=effect_destroyObject,--wrap=effect_spawnAttachments
        -Wl,--wrap=model_loadDef,--wrap=model_loadAnimTable)
    add_test(NAME widescreen_views COMMAND test_widescreen_views)
    target_sources(test_play_side PRIVATE tests/group_cases.c tests/sprite_cases.c tests/point_cases.c tests/slide_cases.c)
    target_compile_definitions(test_play_side PRIVATE __real_rope_drawEffect=fixture_rope_drawEffect
        __real_rope_drawLine=fixture_rope_drawLine __real_effect_drawEffectObj=fixture_effect_drawEffectObj
        __real_particle_drawQuadParticle=fixture_particle_drawQuadParticle
        __real_particle_drawQuadSprite=fixture_particle_drawQuadSprite
        __real_particle_drawStreakParticle=fixture_particle_drawStreakParticle
        __real_effect_drawQuadEffect=fixture_effect_drawQuadEffect __real_beam_drawTracer=fixture_beam_drawTracer
        __real_effect_drawQuadFx=fixture_effect_drawQuadFx __real_view_allocViews=fixture_view_allocViews)
    add_test(NAME play_side COMMAND test_play_side)
    add_test(NAME play_surfaces COMMAND test_play_surfaces)
    add_test(NAME play_reticle_scene COMMAND test_play_reticle_scene)
    add_test(NAME play_cpuwrite COMMAND test_play_cpuwrite)
    # It looks at the color of the software picture, which play leaves out (need_only.h).
    set_tests_properties(play_cpuwrite PROPERTIES ENVIRONMENT CONKER_FULL_PICTURE=1)
    # A 32-bit program draws every picture in full (redraw.h).
    set(skip $<IF:$<BOOL:${PORT_64BIT}>,skip,full>)
    add_test(NAME play_need COMMAND test_play_need ${skip})
    # Random tasks, once with each picture in full and once without the color where nobody reads it.
    target_sources(test_play_need PRIVATE tests/need_random_cases.c)
    foreach(seed 1 2 3)
      add_test(NAME play_need_random_${seed} COMMAND sh -c
               "CONKER_FULL_PICTURE=1 $<TARGET_FILE:test_play_need> random ${seed} 600 > need${seed}-full.txt && $<TARGET_FILE:test_play_need> random ${seed} 600 > need${seed}.txt && cmp need${seed}-full.txt need${seed}.txt")
    endforeach()
    if(PORT_64BIT)
      # A redraw with another end than its task: the colors stay right, and each later picture is full. After two such
      # redraws, the pixels keep the color from before. The kinds: a stop before the first draw, one answer more, and
      # another noise word (redraw.h).
      add_test(NAME play_need_fault COMMAND sh -c
               "CONKER_FULL_PICTURE=1 $<TARGET_FILE:test_play_need> random 4 300 > need4-full.txt && $<TARGET_FILE:test_play_need> random 4 300 100 > need4.txt 2> need4.log && cmp need4-full.txt need4.txt && grep 'Each picture is full from here' need4.log")
      # Each task drawn again in random boxes and without a box: both must leave the same.
      add_test(NAME play_need_boxes COMMAND test_play_need boxes 1 600)
      foreach(reader pause effect task)
        foreach(errors 1 2)
          foreach(kind 0 -1 -2)
            add_test(NAME play_need_fault_${reader}_${errors}_${kind}
                     COMMAND test_play_need fault-${reader} ${errors} ${kind})
          endforeach()
        endforeach()
      endforeach()
      if(NOT PORT_SANITIZE)
        # Without the addresses for the first, the second or the third copy: each picture is full, and the program has
        # all its addresses again. The last limit is enough for the three copies. The sanitizers need more than this.
        foreach(limit 6000000 11000000 15000000)
          add_test(NAME play_need_addresses_${limit} COMMAND sh -c
                   "ulimit -v ${limit} && $<TARGET_FILE:test_play_need> full && $<TARGET_FILE:test_play_need> room")
        endforeach()
        add_test(NAME play_need_addresses_17500000 COMMAND sh -c "ulimit -v 17500000 && $<TARGET_FILE:test_play_need> skip")
      endif()
    endif()
    foreach(full CONKER_FULL_PICTURE=1 CONKER_LIVE_COMPARE=none PORT_ORACLE_REPLAY=none
                 PORT_LIVE_VIDEO_FD=1)
      add_test(NAME play_need_${full} COMMAND test_play_need full)
      set_tests_properties(play_need_${full} PROPERTIES ENVIRONMENT ${full})
    endforeach()
    add_test(NAME play_need_PORT_PICTURE_HASH COMMAND test_play_need full)
    set_tests_properties(play_need_PORT_PICTURE_HASH PROPERTIES ENVIRONMENT "PORT_PICTURE=1;PORT_PICTURE_HASH=/dev/null")
    # Lists that stop play (exit code 2). The test looks at the picture when the program ends.
    target_link_options(test_play_need PRIVATE -Wl,--wrap=host_exit)
    foreach(stop root end call deep)
      add_test(NAME play_need_${stop} COMMAND sh -c "$<TARGET_FILE:test_play_need> ${stop}; test \$? = 2")
    endforeach()
    add_test(NAME play_need_replay COMMAND test_play_need ${skip})
    set_tests_properties(play_need_replay PROPERTIES ENVIRONMENT
                         "CONKER_FULL_PICTURE=0;PORT_ORACLE_REPLAY=none")
    # The game stops with this message (port_fatal aborts).
    add_test(NAME play_need_compare COMMAND sh -c
             "$<TARGET_FILE:test_play_need> skip 2>&1 | grep 'does not go with CONKER_LIVE_COMPARE'")
    set_tests_properties(play_need_compare PROPERTIES ENVIRONMENT "CONKER_FULL_PICTURE=0;CONKER_LIVE_COMPARE=none")
    add_test(NAME draw_census COMMAND python3 -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/draw_census_check.py
             $<TARGET_FILE:test_draw_census>)
  endif()
endif()

add_executable(test_overlay tests/test_overlay.c)
target_link_libraries(test_overlay PRIVATE port)
add_test(NAME overlay COMMAND test_overlay)

# The addresses for the copies of RT64 play (src/picture/redraw.h).
add_executable(test_play_window tests/test_play_window.c src/play/play_window.c)
add_test(NAME play_window COMMAND test_play_window)
set_tests_properties(play_window PROPERTIES SKIP_RETURN_CODE 77)

# The maths agrees with the N64: float rounding, wrapping overflow, sqrtf correctly rounded.
add_executable(test_semantics tests/test_semantics.c)
target_link_libraries(test_semantics PRIVATE m)
add_test(NAME semantics COMMAND test_semantics)

# ADR 0024. Test the play math without RT64. Use the game's layouts,
# projection and fixed-point conversion without starting a renderer.
add_library(game_widescreen_test OBJECT
            ../conker/src/game/View/ViewLayout/viewlayout.c ../conker/src/game/View/Views/views.c
            ../conker/src/game/View/Projection/projection.c ../conker/src/game/Prop/FrustumTest/frustumtest.c
            ../conker/src/game/Env/Sky/sky.c
            ../conker/src/libultra/gu/guPerspectiveF.c ../conker/src/libultra/gu/mtxutil.c
            ../conker/src/libultra/gu/cosf.c ../conker/src/libultra/gu/sinf.c)
set_target_properties(game_widescreen_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
# Hide symbols in both targets so Clang's sanitizer link can discard unused functions.
target_compile_options(game_widescreen_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_widescreen_math tests/test_widescreen_math.c src/play/widescreen_math.c src/platform/mathasm.c
               src/asm/cylinderinview.c src/asm/quadinview.c src/asm/shared.c $<TARGET_OBJECTS:game_widescreen_test>)
if(WIN32)
  # The PE linker resolves references before --gc-sections drops the unused functions.
  target_sources(test_widescreen_math PRIVATE tests/widescreen_math_stubs.c)
endif()
target_include_directories(test_widescreen_math SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_widescreen_math PRIVATE VERSION=VERSION_US)
target_compile_options(test_widescreen_math PRIVATE -fvisibility=hidden -ffunction-sections)
target_link_options(test_widescreen_math PRIVATE -Wl,--gc-sections)
target_link_libraries(test_widescreen_math PRIVATE port_game_abi m)
add_test(NAME widescreen_math COMMAND test_widescreen_math)

# Game structs have the N64 layout: an Mtx (8-byte members) is 64 bytes and 8-aligned.
add_executable(test_game_abi tests/test_game_abi.c)
target_include_directories(test_game_abi BEFORE PRIVATE include)
target_link_libraries(test_game_abi PRIVATE port_game_abi)
add_test(NAME game_abi COMMAND test_game_abi)

# The C equivalents of hand-written assembly and of the SDK's libc routines (ADR 0008).
add_executable(test_equivalents tests/test_equivalents.c src/asm/rand64.c src/platform/mathasm.c src/data/inflate.c src/platform/paging.c
               src/platform/libc.c ${PORT_ASM_COLLISION})
target_include_directories(test_equivalents BEFORE PRIVATE include)
target_include_directories(test_equivalents SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_equivalents PRIVATE VERSION=VERSION_US)
# math_mtxRotateRPY (mathasm.c) calls cosf and sinf, which the test does not call: the host's libm resolves them.
target_link_libraries(test_equivalents PRIVATE port_game_abi m)
# The paging test stores the address of its static heap in a 32-bit word.
target_link_options(test_equivalents PRIVATE ${PORT_TEST_LOW_LINK})
add_test(NAME equivalents COMMAND test_equivalents)
# The two test files that see both port/rand64.h and conker/collision.h take the game's view of collision.h, where
# a port edit declares math_randomU8 s32 (port/docs/questions.md, question 67). Only these files:
# the C versions under test keep the view that the platform library compiles them with.
set_source_files_properties(tests/test_equivalents.c tests/equiv_runner.c PROPERTIES COMPILE_DEFINITIONS NATIVE_PORT=1)

# The equivalence tool (port/tools/equiv, ADR 0008): the interpreter's own tests, then each C version of a
# hand-written routine against the original routine's words, run in the interpreter, on the cases of its spec.
# The wave routine reads the game's binary-angle cosine table.
add_executable(equiv_runner tests/equiv_runner.c src/platform/mathasm.c src/data/inflate.c src/platform/libc.c ${PORT_ASM}
               ../conker/src/game_22B560.c)
target_link_libraries(equiv_runner PRIVATE port_game_abi)
target_include_directories(equiv_runner BEFORE PRIVATE include)
target_include_directories(equiv_runner SYSTEM PRIVATE ../conker/include)
target_compile_definitions(equiv_runner PRIVATE VERSION=VERSION_US)
# The runner sets the .bss labels of scriptinterp.s to their N64 addresses (absolute symbols). In the 64-bit build,
# GCC reaches an external variable with a 32-bit relative offset, which a position-independent program cannot take
# to an absolute symbol, so the runner is linked as the program is (PORT_TEST_LOW_LINK).
target_link_options(equiv_runner PRIVATE ${PORT_TEST_LOW_LINK})
# anim_buildBoneMatrices (src/asm/bonematrices.c): the runner defines fakes of the five handlers that it calls.
add_test(NAME equiv COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/harness.py $<TARGET_FILE:equiv_runner>
         --expect ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv --build ${CMAKE_C_COMPILER_ID}-${CMAKE_BUILD_TYPE})
# A case file (the form that a capture writes) replays: save the generated cases of some specs, run them again.
add_test(NAME equiv_replay COMMAND sh -c "rm -f equiv_cases.jsonl && python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/harness.py $<TARGET_FILE:equiv_runner> rand64 proptris groundquery propboxquery propground actorground --save equiv_cases.jsonl --expect ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv >/dev/null && python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/harness.py $<TARGET_FILE:equiv_runner> rand64 proptris groundquery propboxquery propground actorground --cases equiv_cases.jsonl --expect ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv")

# harness.py --jobs 1 and harness.py with more workers print the same output and save the same cases.
add_test(NAME equiv_jobs COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/equiv_jobs_check.py $<TARGET_FILE:equiv_runner>
         ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv ${CMAKE_C_COMPILER_ID}-${CMAKE_BUILD_TYPE})

# port/ci.sh runs the tests of a build in parallel (ctest -j). Each equiv test starts one worker process for each
# CPU, so they share the lock equiv_cpus: CTest runs one of them at a time, and the small tests beside it. Only
# equiv_replay writes in the build directory (equiv_cases.jsonl). equiv_jobs writes in a temporary directory of its
# own. A time limit, so that a hang fails the test (measured on 32 CPUs, in the Release builds: equiv 12 to 13 s,
# equiv_replay 8 to 10 s, equiv_jobs 16 to 18 s).
# The build option PORT_FLUSH_DENORMALS: every spec under the VR4300's FS rule and a runner with FTZ and DAZ
# (harness.py --flush). The rows of expected.tsv with the mode flush apply only here.
add_test(NAME equiv_flush COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/harness.py $<TARGET_FILE:equiv_runner>
         --flush --expect ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv
         --build ${CMAKE_C_COMPILER_ID}-${CMAKE_BUILD_TYPE})
set_tests_properties(equiv equiv_replay equiv_jobs equiv_flush PROPERTIES TIMEOUT 300 RESOURCE_LOCK equiv_cpus)
# The deep run (docs/research/hasm-equiv.md, "Fixed cases and the deep run"): the specs of EQUIV_DEEP, a list of spec
# routines or "all", with 20 times the generated cases. port/ci.sh sets it in the Release builds, for the specs whose
# spec file or C version changed (tools/equiv/deep.py). When it is empty, the test does not exist. Every spec takes
# about 167 s in GCC Release on 32 CPUs (511 s before the specs ran at once), so this test has its own time limit.
set(EQUIV_DEEP "" CACHE STRING "The specs of the test equiv_deep (a list, or all); empty: no such test")
if(EQUIV_DEEP)
  set(equiv_deep_specs ${EQUIV_DEEP})
  list(REMOVE_ITEM equiv_deep_specs all)
  add_test(NAME equiv_deep COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/harness.py $<TARGET_FILE:equiv_runner>
           ${equiv_deep_specs} --count 20 --expect ${CMAKE_CURRENT_SOURCE_DIR}/tools/equiv/expected.tsv
           --build ${CMAKE_C_COMPILER_ID}-${CMAKE_BUILD_TYPE})
  set_tests_properties(equiv_deep PROPERTIES TIMEOUT 1500 RESOURCE_LOCK equiv_cpus)
endif()

# The ROM data objects survive the boot and hold the unpacked values (needs the ROM: skipped without it).
add_test(NAME romdata_boot COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/romdata_boot_check.py $<TARGET_FILE:conker>
         ${CMAKE_C_COMPILER_ID}-${CMAKE_BUILD_TYPE})
set_tests_properties(romdata_boot PROPERTIES SKIP_RETURN_CODE 77)
# Free play with the camera in zone 0 of level 7 (needs the ROM: skipped without it).
add_executable(water_zone tests/water_zone.c)
add_test(NAME water_zone COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/water_zone_check.py $<TARGET_FILE:water_zone>
         $<TARGET_FILE:conker> ${CMAKE_CROSSCOMPILING_EMULATOR})
set_tests_properties(water_zone PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200)
if(PORT_ROM_TABLES)
  # The check and release programs of port/package/romtables.py, made from conker at test time (needs the ROM and the
  # extract: skipped without them).
  add_test(NAME romtables_check COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/romtables_check.py $<TARGET_FILE:conker>)
  set_tests_properties(romtables_check PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200)
endif()
add_test(NAME oracle_recording_size COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/oracle_recording_size_check.py
         $<TARGET_FILE:conker>)
set_tests_properties(oracle_recording_size PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME oracle_heap_refusals COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/oracle_heap_refusals_check.py
         $<TARGET_FILE:conker>)
set_tests_properties(oracle_heap_refusals PROPERTIES SKIP_RETURN_CODE 77)
# The ROM data table comes from committed files only. Where the extract exists, it equals the extract's table
# (skipped without the extract, which only the ROM can produce).
add_test(NAME romdata_table_extract COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/romdata_table_check.py ${STUBS}
         ${CMAKE_CURRENT_SOURCE_DIR}/../conker)
set_tests_properties(romdata_table_extract PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_host_file tests/test_host_file.c)
target_include_directories(test_host_file BEFORE PRIVATE include)
target_link_libraries(test_host_file PRIVATE port_host)
add_test(NAME host_large_file COMMAND test_host_file)
add_executable(test_stall tests/test_stall.c)
target_include_directories(test_stall BEFORE PRIVATE include)
target_link_libraries(test_stall PRIVATE port_host)
add_test(NAME stall_log COMMAND test_stall)
add_executable(test_host_sleep tests/test_host_sleep.c)
target_include_directories(test_host_sleep BEFORE PRIVATE include)
target_link_libraries(test_host_sleep PRIVATE port_host)
add_test(NAME host_sleep_until COMMAND test_host_sleep)
add_executable(test_host_create tests/test_host_create.c)
target_include_directories(test_host_create BEFORE PRIVATE include)
target_link_libraries(test_host_create PRIVATE port_host)
add_test(NAME host_create_new COMMAND test_host_create)
add_executable(test_host_buffer tests/test_host_buffer.c)
target_include_directories(test_host_buffer BEFORE PRIVATE include)
target_link_libraries(test_host_buffer PRIVATE port_host)
# In the 64-bit build it maps the host memory below 4 GB, so it is linked as the program is: the brk heap then starts
# above the fixed ranges (host.c).
target_link_options(test_host_buffer PRIVATE ${PORT_TEST_LOW_LINK})
add_test(NAME host_buffer COMMAND test_host_buffer)

if(WIN32)
  add_executable(test_livechannels tests/test_livechannels.c)
  target_link_libraries(test_livechannels PRIVATE port_host)
  add_test(NAME liveaudio COMMAND test_livechannels audio)
  add_test(NAME livechannels COMMAND test_livechannels channels)
  add_test(NAME live_rdp_refused COMMAND test_livechannels rdp)
  add_test(NAME livemix COMMAND test_livechannels mix)
  set_tests_properties(live_rdp_refused PROPERTIES PASS_REGULAR_EXPRESSION
                       "replay hid the RT64 pipe.*PORT_LIVE_RDP_FD: the RT64 pipe is not available on Windows"
                       FAIL_REGULAR_EXPRESSION "play continued")
  set_tests_properties(liveaudio livechannels live_rdp_refused livemix PROPERTIES TIMEOUT 30)
  # The launcher's Python side under Windows Python: the audio helper (tools/live_audio.py) with SDL's dummy
  # driver, fed by host_liveAudio, and the pipes of tools/oschannel.py. They need a Windows python.exe
  # (PORT_WIN_PYTHON) and SDL2.dll from port/front/build.sh --windows. Without them the tests show as not run.
  add_executable(live_audio_sender tests/live_audio_sender.c)
  target_link_libraries(live_audio_sender PRIVATE port_host)
  set(PORT_WIN_PYTHON "" CACHE FILEPATH "Windows python.exe for the launcher tests under Wine")
  set(PORT_WIN_SDL2 ${CMAKE_CURRENT_SOURCE_DIR}/build/front/windows/SDL2.dll CACHE FILEPATH "SDL2.dll for them")
  add_test(NAME liveaudio_helper COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} ${PORT_WIN_PYTHON} -B
           ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_live_audio.py -v WindowsHelper PlayerTest)
  add_test(NAME oschannel_pipes COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} ${PORT_WIN_PYTHON} -B
           ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_oschannel.py -v WindowsIntegration)
  set_tests_properties(liveaudio_helper oschannel_pipes PROPERTIES TIMEOUT 120
                       ENVIRONMENT "CONKER_TEST_AUDIO_SENDER=$<TARGET_FILE:live_audio_sender>;CONKER_TEST_SDL2=${PORT_WIN_SDL2}")
  if(NOT EXISTS "${PORT_WIN_PYTHON}" OR NOT EXISTS "${PORT_WIN_SDL2}")
    set_tests_properties(liveaudio_helper oschannel_pipes PROPERTIES DISABLED ON)
  endif()

  add_executable(test_host_stack tests/test_host_stack.c)
  target_compile_definitions(test_host_stack PRIVATE PORT_IMAGE_BASE=${PORT_IMAGE_BASE})
  target_link_libraries(test_host_stack PRIVATE port_host)
  target_link_options(test_host_stack PRIVATE ${PORT_TEST_LOW_LINK})
  add_test(NAME host_stack COMMAND test_host_stack)
  set_tests_properties(host_stack PROPERTIES ENVIRONMENT "PORT_MEMMAP=0" FAIL_REGULAR_EXPRESSION "memmap")
  add_test(NAME host_stack_map COMMAND test_host_stack)
  set(hex "0x[0-9A-F]+")
  # Each game thread's stack is in the host range at 0x40000000.
  set(high "low=0x4[0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F] high=0x4[0-9A-F]+")
  string(CONCAT map_pattern
         "conker: memmap image base=${PORT_IMAGE_BASE}\r?\n"
         "conker: memmap region base=${hex} size=${hex} state=${hex} protect=${hex} type=${hex}\r?\n"
         ".*memmap stack thread=0 ${high}.*memmap stack thread=1 ${high}.*memmap stack thread=2 ${high}.*done")
  set_tests_properties(host_stack_map PROPERTIES ENVIRONMENT "PORT_MEMMAP=1"
                       PASS_REGULAR_EXPRESSION "${map_pattern}"
                       FAIL_REGULAR_EXPRESSION "VirtualQuery failed")
  # Each stop of test_host_stack.c passes only with its reason, and the faults also with onFault's message.
  foreach(mode boundary below justbelow above invalid taken)
    add_test(NAME host_stack_${mode} COMMAND test_host_stack ${mode})
    set_tests_properties(host_stack_${mode} PROPERTIES ENVIRONMENT "PORT_MEMMAP=0")
  endforeach()
  foreach(id 0 1)
    add_test(NAME host_stack_fault${id} COMMAND test_host_stack fault${id})
    set_tests_properties(host_stack_fault${id} PROPERTIES ENVIRONMENT "PORT_MEMMAP=0" PASS_REGULAR_EXPRESSION
                         "conker: segmentation fault \\(write\\) at 0x00000010 .*test_host_stack: stopped as expected")
  endforeach()
  foreach(id 0 1)
    add_test(NAME host_stack_overflow${id} COMMAND test_host_stack overflow${id})
    set_tests_properties(host_stack_overflow${id} PROPERTIES ENVIRONMENT "PORT_MEMMAP=0" PASS_REGULAR_EXPRESSION
                         "conker: stack overflow\r?\n.*test_host_stack: stopped as expected")
  endforeach()
endif()

# The generic byte-order converter and the generated type table (ADR 0013).
add_executable(test_typeconv tests/test_typeconv.c)
target_include_directories(test_typeconv BEFORE PRIVATE include)
target_link_libraries(test_typeconv PRIVATE port_host)
add_test(NAME typeconv COMMAND test_typeconv)
add_executable(test_audiomixer tests/test_audiomixer.c)
target_include_directories(test_audiomixer SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_audiomixer PRIVATE VERSION=VERSION_US)
target_link_libraries(test_audiomixer PRIVATE port_game_abi port_platform port_host)
target_link_options(test_audiomixer PRIVATE ${PORT_TEST_LOW_LINK})
add_test(NAME audiomixer COMMAND test_audiomixer)
set_tests_properties(audiomixer PROPERTIES ENVIRONMENT "PORT_AUDIO_MIXER=1")
# The shadow mix of the Music, Effects and Speech volumes: real tasks, the volume channel and the
# live audio bridge. Linux: the channels are socket pairs.
if(NOT WIN32)
  add_executable(test_mixshadow tests/test_mixshadow.c)
  target_include_directories(test_mixshadow SYSTEM PRIVATE ../conker/include ../conker/src/libultra/audio)
  target_compile_definitions(test_mixshadow PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_mixshadow PRIVATE port_game_abi port_platform port_host)
  # --wrap: the test makes realloc fail (no memory for the kinds of the voices).
  target_link_options(test_mixshadow PRIVATE ${PORT_TEST_LOW_LINK} -Wl,--wrap=realloc)
  add_test(NAME mixshadow COMMAND test_mixshadow)
endif()

add_test(NAME audiomixer_rsp COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_rsp_diff.py)
set_tests_properties(audiomixer_rsp PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "CC=${CMAKE_C_COMPILER}")

add_executable(test_avmode tests/test_avmode.c)
target_include_directories(test_avmode SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_avmode PRIVATE VERSION=VERSION_US)
target_link_libraries(test_avmode PRIVATE port_game_abi)
add_test(NAME av_mode COMMAND test_avmode)

add_executable(test_realtime tests/test_realtime.c)
target_include_directories(test_realtime SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_realtime PRIVATE VERSION=VERSION_US)
target_link_libraries(test_realtime PRIVATE port_game_abi)
add_test(NAME realtime_deadlines COMMAND test_realtime)

add_executable(test_aifrequency tests/test_aifrequency.c)
target_include_directories(test_aifrequency SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_aifrequency PRIVATE VERSION=VERSION_US)
target_link_libraries(test_aifrequency PRIVATE port_game_abi port_platform port_host)
add_test(NAME aifrequency COMMAND test_aifrequency)
add_executable(test_livepad tests/test_livepad.c)
target_include_directories(test_livepad SYSTEM PRIVATE ../conker/include)
target_include_directories(test_livepad BEFORE PRIVATE include)
target_compile_definitions(test_livepad PRIVATE VERSION=VERSION_US)
target_link_libraries(test_livepad PRIVATE port_game_abi)
add_test(NAME livepad COMMAND test_livepad)
# The cameras that C left and C right turn (src/platform/cameraturn.c), with the game's own function.
add_library(game_manualorbit_test OBJECT ../conker/src/game/Camera/ManualOrbit/manualorbit.c)
set_target_properties(game_manualorbit_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_manualorbit_test PRIVATE ${GAME_COMMON_OPTIONS} -w)
add_executable(test_cameraturn tests/test_cameraturn.c $<TARGET_OBJECTS:game_manualorbit_test>)
target_include_directories(test_cameraturn SYSTEM PRIVATE ../conker/include)
target_include_directories(test_cameraturn BEFORE PRIVATE include)
target_compile_definitions(test_cameraturn PRIVATE VERSION=VERSION_US)
target_link_libraries(test_cameraturn PRIVATE port_game_abi)
target_link_options(test_cameraturn PRIVATE -Wl,--wrap=camera_updateManualOrbit)
add_test(NAME cameraturn COMMAND test_cameraturn)
# The player's save: the blocks that the game writes reach the launcher (tools/player_save.py).
if(NOT WIN32)
  add_executable(test_live_save tests/test_live_save.c)
  target_include_directories(test_live_save SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_live_save BEFORE PRIVATE include)
  target_compile_definitions(test_live_save PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_live_save PRIVATE port_game_abi port_host)
  add_test(NAME live_save COMMAND test_live_save)
  # Up to four controllers in free play: the boot mask and the four pad words of a read (port/src/platform/cont.c).
  add_executable(test_live_pads tests/test_live_pads.c)
  target_include_directories(test_live_pads SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_live_pads BEFORE PRIVATE include)
  target_compile_definitions(test_live_pads PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_live_pads PRIVATE port_game_abi port_host)
  add_test(NAME live_pads COMMAND test_live_pads)
  # The look record of the modern controls (port/src/play/play_look.c), as a game has it and with the script tool.
  add_executable(test_play_look tests/test_play_look.c src/play/play_look.c)
  add_executable(test_look_script tests/test_play_look.c src/play/play_look.c tests/look_script.c)
  target_compile_definitions(test_look_script PRIVATE PORT_LOOK_SCRIPT=1)
  foreach(target test_play_look test_look_script)
    target_include_directories(${target} SYSTEM PRIVATE ../conker/include)
    target_include_directories(${target} BEFORE PRIVATE include)
    target_compile_definitions(${target} PRIVATE VERSION=VERSION_US)
    target_link_libraries(${target} PRIVATE port_game_abi port_host m)
  endforeach()
  # The free camera (port/src/play/play_freecam.c) in a small world.
  add_executable(test_play_freecam tests/test_play_freecam.c src/play/play_freecam.c)
  target_include_directories(test_play_freecam SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_play_freecam BEFORE PRIVATE include)
  target_compile_definitions(test_play_freecam PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_play_freecam PRIVATE port_game_abi m)
  add_test(NAME play_freecam COMMAND test_play_freecam)
  # The same in random rooms, with the game's own C turn.
  add_library(game_orbit_test OBJECT ../conker/src/game/Camera/ManualOrbit/manualorbit.c)
  set_target_properties(game_orbit_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_orbit_test PRIVATE ${GAME_COMMON_OPTIONS} -w)
  add_executable(test_freecam_rooms tests/test_freecam_rooms.c src/play/play_freecam.c $<TARGET_OBJECTS:game_orbit_test>)
  target_include_directories(test_freecam_rooms SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_freecam_rooms BEFORE PRIVATE include)
  target_compile_definitions(test_freecam_rooms PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_freecam_rooms PRIVATE port_game_abi m)
  add_test(NAME freecam_rooms COMMAND test_freecam_rooms)
  # C-down in the free camera, with the game's own camera_updateFollow, camera_loadDistancePreset and springs.
  add_library(game_camerabehind_test OBJECT ../conker/src/game/Camera/camera_camera.c ../conker/src/game/Math/Spring/spring.c
              ../conker/src/game/Math/BinAngle/binangle.c ../conker/src/game/Math/AngleLerp/anglelerp.c)
  set_target_properties(game_camerabehind_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_camerabehind_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  add_executable(test_camera_behind tests/test_camera_behind.c src/play/play_freecam.c
                 $<TARGET_OBJECTS:game_camerabehind_test>)
  target_include_directories(test_camera_behind SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_camera_behind BEFORE PRIVATE include)
  target_compile_definitions(test_camera_behind PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_camera_behind PRIVATE port_game_abi m)
  target_link_options(test_camera_behind PRIVATE -no-pie -Wl,--gc-sections,--wrap=camera_updateFollow)
  add_test(NAME camera_behind COMMAND test_camera_behind)
  add_test(NAME play_look COMMAND test_play_look)
  add_test(NAME look_script COMMAND test_look_script)
  add_executable(test_play_aim tests/test_play_aim.c src/play/play_aim.c)
  target_include_directories(test_play_aim SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_play_aim BEFORE PRIVATE include)
  target_compile_definitions(test_play_aim PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_play_aim PRIVATE port_game_abi m)
  add_test(NAME play_aim COMMAND test_play_aim)
  add_executable(test_play_reticle tests/test_play_reticle.c src/play/play_reticle.c)
  target_include_directories(test_play_reticle SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_play_reticle BEFORE PRIVATE include)
  target_compile_definitions(test_play_reticle PRIVATE VERSION=VERSION_US PORT_LOOK_SCRIPT=1)
  target_link_libraries(test_play_reticle PRIVATE port_game_abi m)
  add_test(NAME play_reticle COMMAND test_play_reticle)
  add_test(NAME play_reticle_off COMMAND test_play_reticle off)
  # Rumble Paks in free play: the pak mask, the game's own motor calls on cont.c's pak and PIF, and the motor byte of
  # each read (port/src/platform/cont.c).
  add_library(game_motor_test OBJECT ../conker/src/init/Cont/MotorInit/motorinit.c ../conker/src/init/Cont/Motor/motor.c)
  set_target_properties(game_motor_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_motor_test PRIVATE ${GAME_COMMON_OPTIONS} -w)
  add_executable(test_live_paks tests/test_live_paks.c $<TARGET_OBJECTS:game_motor_test>)
  target_include_directories(test_live_paks SYSTEM PRIVATE ../conker/include)
  target_include_directories(test_live_paks BEFORE PRIVATE include)
  target_compile_definitions(test_live_paks PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_live_paks PRIVATE port_game_abi port_host)
  add_test(NAME live_paks COMMAND test_live_paks)
endif()

# IDO's float and double to unsigned conversion against the US build's sequence (port/src/platform/idoconv.c).
add_executable(test_idoconv tests/test_idoconv.c)
target_include_directories(test_idoconv BEFORE PRIVATE include)
target_link_libraries(test_idoconv PRIVATE port_host)
add_test(NAME idoconv COMMAND test_idoconv)
# The VALUE compare of the oracle, on small recordings made in the test (port/src/replay/oraclevalue.c).
add_executable(test_oraclevalue tests/test_oraclevalue.c)
target_include_directories(test_oraclevalue BEFORE PRIVATE include)
target_link_libraries(test_oraclevalue PRIVATE port_host)
add_test(NAME oraclevalue COMMAND test_oraclevalue)
# The heap refusal list of the oracle, on small recordings and lists made in the test (port/src/replay/heaprefusal.c).
add_executable(test_heaprefusal tests/test_heaprefusal.c)
target_include_directories(test_heaprefusal BEFORE PRIVATE include)
target_link_libraries(test_heaprefusal PRIVATE port_host)
add_test(NAME heaprefusal COMMAND test_heaprefusal)
# The 64-bit size rule of the list in every build: the same test with HREFUSE_WIDE, linked with
# its own copy of heaprefusal.c built the same way.
add_executable(test_heaprefusal_wide tests/test_heaprefusal.c src/replay/heaprefusal.c)
target_compile_definitions(test_heaprefusal_wide PRIVATE HREFUSE_WIDE=1)
target_include_directories(test_heaprefusal_wide BEFORE PRIVATE include)
target_link_libraries(test_heaprefusal_wide PRIVATE port_host)
add_test(NAME heaprefusal_wide COMMAND test_heaprefusal_wide)
# The game's memory layout (memorylayout.c), built as the game build builds it: the heap's end, the RDP output buffer
# and the decompress area move up by PORT_HEAP_SHIFT: 0 at 32 bits, 0x20000 at 64 bits.
add_library(game_memorylayout OBJECT ../conker/src/init/Heap/MemoryLayout/memorylayout.c)
set_target_properties(game_memorylayout PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_memorylayout PRIVATE ${GAME_COMMON_OPTIONS} -w)
add_executable(test_memorylayout tests/test_memorylayout.c $<TARGET_OBJECTS:game_memorylayout>)
target_include_directories(test_memorylayout BEFORE PRIVATE include)
target_link_libraries(test_memorylayout PRIVATE port_game_abi)
add_test(NAME memorylayout COMMAND test_memorylayout)
# The walk of the measured audio calls, on records made in the test (port/src/replay/audiocalls.c).
add_executable(test_audiocalls tests/test_audiocalls.c)
target_include_directories(test_audiocalls BEFORE PRIVATE include)
target_link_libraries(test_audiocalls PRIVATE port_host)
add_test(NAME audiocalls COMMAND test_audiocalls)
# The hand-written converter rules, on small files made in the test (ADR 0013).
add_executable(test_convert tests/test_convert.c)
target_include_directories(test_convert BEFORE PRIVATE include)
target_link_libraries(test_convert PRIVATE port_platform port_host)
add_test(NAME convert COMMAND test_convert)
# The game's reads of the mapped ROM: rom_copyUncached, built as the game build builds it, and the cartridge
# check's IO_READ of the boot code (ADR 0012), on an image made in the test.
add_library(game_romdma OBJECT ../conker/src/init/Rom/RomDma/romdma.c)
set_target_properties(game_romdma PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_romdma PRIVATE ${GAME_COMMON_OPTIONS} -w)
if(PORT_WINDOW_H)
  # rom_copyUncached makes its register and ROM addresses from 32-bit words, so it needs the rewrite of the game's objects.
  get_target_property(game_launcher game C_COMPILER_LAUNCHER)
  set_target_properties(game_romdma PROPERTIES C_COMPILER_LAUNCHER "${game_launcher}")
  add_dependencies(game_romdma gamedefs)
endif()
add_executable(test_romwords tests/test_romwords.c $<TARGET_OBJECTS:game_romdma>)
target_include_directories(test_romwords BEFORE PRIVATE include)
target_include_directories(test_romwords SYSTEM PRIVATE ../conker/include ../conker/include/2.0L ../conker/include/2.0L/PR)
target_compile_definitions(test_romwords PRIVATE VERSION=VERSION_US)
target_link_libraries(test_romwords PRIVATE port_game_abi port_host)
add_test(NAME romwords COMMAND test_romwords)

# The game types that view a host-order word through halves or bytes read the N64's bits (ADR 0013).
add_executable(test_host_order_views tests/test_host_order_views.c)
set_target_properties(test_host_order_views PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
target_compile_options(test_host_order_views PRIVATE -w)
target_include_directories(test_host_order_views SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_host_order_views PRIVATE NATIVE_PORT=1 VERSION=VERSION_US)
target_link_libraries(test_host_order_views PRIVATE port_game_abi)
add_test(NAME host_order_views COMMAND test_host_order_views)

# script_query and script_command (taskset.c), built as the game build builds them, called with
# known arguments. The test defines the file's other symbols.
add_library(game_taskset OBJECT ../conker/src/game/Script/TaskSet/taskset.c)
set_target_properties(game_taskset PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_taskset PRIVATE ${GAME_COMMON_OPTIONS} -w)
add_executable(test_scriptargs tests/test_scriptargs.c $<TARGET_OBJECTS:game_taskset>)
set_target_properties(test_scriptargs PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
target_compile_options(test_scriptargs PRIVATE -w)
target_link_libraries(test_scriptargs PRIVATE port_game_abi)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_taskset PRIVATE -fsanitize=address -fno-omit-frame-pointer)
  target_link_options(test_scriptargs PRIVATE -fsanitize=address)
endif()
add_test(NAME scriptargs COMMAND test_scriptargs)

# Compile the shared handler with the game's flags. The test supplies only the spawn callee.
add_library(game_swarmcmd_test OBJECT ../conker/src/game/Script/SwarmCmd/swarmcmd.c)
set_target_properties(game_swarmcmd_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_swarmcmd_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden -ffunction-sections)
add_executable(test_swarm_script tests/test_swarm_script.c $<TARGET_OBJECTS:game_swarmcmd_test>)
target_include_directories(test_swarm_script SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_swarm_script PRIVATE VERSION=VERSION_US)
target_link_libraries(test_swarm_script PRIVATE port_game_abi)
target_link_options(test_swarm_script PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_swarmcmd_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME swarm_script COMMAND test_swarm_script)

# Exercise the shared swarm constructor and target updates with the game's native layout.
add_library(game_swarmcentre_test OBJECT ../conker/src/game/Swarm/SwarmCentre/swarmcentre.c)
set_target_properties(game_swarmcentre_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_swarmcentre_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_swarm_targets tests/test_swarm_targets.c $<TARGET_OBJECTS:game_swarmcentre_test>)
target_include_directories(test_swarm_targets SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_swarm_targets PRIVATE VERSION=VERSION_US)
target_link_libraries(test_swarm_targets PRIVATE port_game_abi m)
target_link_options(test_swarm_targets PRIVATE -Wl,--gc-sections)
add_test(NAME swarm_targets COMMAND test_swarm_targets)

# The swarm actors that watch an idle actor. Keep anim_isIdleWatched only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_idlewatchers_test OBJECT ../conker/src/game/Anim/IdleAnim/idleanim.c)
  set_target_properties(game_idlewatchers_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_idlewatchers_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_idlewatchers_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_idle_watchers tests/test_idle_watchers.c $<TARGET_OBJECTS:game_idlewatchers_test>)
  target_include_directories(test_idle_watchers SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_idle_watchers PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_idle_watchers PRIVATE port_game_abi m)
  target_link_options(test_idle_watchers PRIVATE -Wl,--gc-sections)
  add_test(NAME idle_watchers COMMAND test_idle_watchers)
endif()

# The game's formatter with libultra's _Litob (the header overlay port/include/xstdio.h): the zero flag of "%02d" at both
# widths.
add_library(game_printf_test OBJECT ../conker/src/game/Libc/Sprintf/sprintf.c ../conker/src/init/Libc/Xprintf/xprintf.c
            ../conker/src/init/Libc/Xldtob/xldtob.c ../conker/src/libultra/libc/xlitob.c)
set_target_properties(game_printf_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_printf_test PRIVATE ${GAME_COMMON_OPTIONS} -w)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_printf_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_executable(test_printf_zero tests/test_printf_zero.c $<TARGET_OBJECTS:game_printf_test>)
target_include_directories(test_printf_zero SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_printf_zero PRIVATE VERSION=VERSION_US)
target_link_libraries(test_printf_zero PRIVATE port_game_abi)
add_test(NAME printf_zero COMMAND test_printf_zero)

# The ground polygons of the real-time shadow. Keep shadow_emitClippedPolygon and its clip tables.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_shadowpolygon_test OBJECT ../conker/src/game/Shadow/RealTimeShadow/realtimeshadow.c)
  set_target_properties(game_shadowpolygon_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_shadowpolygon_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_shadowpolygon_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_shadow_polygon tests/test_shadow_polygon.c $<TARGET_OBJECTS:game_shadowpolygon_test>)
  target_include_directories(test_shadow_polygon SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_shadow_polygon PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_shadow_polygon PRIVATE port_game_abi m)
  target_link_options(test_shadow_polygon PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_shadowpolygon_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_shadowpolygon_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_shadowpolygon_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME shadow_polygon COMMAND test_shadow_polygon)
endif()

# The data of two rising particles. Keep effect_spawnSegmentParticle and effect_spawnDriftParticle only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_riseparticle_test OBJECT ../conker/src/game/Effects/Oscillator/oscillator.c)
  set_target_properties(game_riseparticle_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_riseparticle_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_riseparticle_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_rise_particle tests/test_rise_particle.c $<TARGET_OBJECTS:game_riseparticle_test>)
  target_include_directories(test_rise_particle SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_rise_particle PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_rise_particle PRIVATE port_game_abi m)
  target_link_options(test_rise_particle PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_riseparticle_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_riseparticle_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_riseparticle_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME rise_particle COMMAND test_rise_particle)
endif()

# The cycle type of the four converging sprites (a stale stack byte). Keep sprite_spawnConverging only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_convergingsprites_test OBJECT ../conker/src/game/Sprite/SpriteRoutines/spriteroutines.c)
  set_target_properties(game_convergingsprites_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_convergingsprites_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_convergingsprites_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_converging_sprites tests/test_converging_sprites.c $<TARGET_OBJECTS:game_convergingsprites_test>)
  target_include_directories(test_converging_sprites SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_converging_sprites PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_converging_sprites PRIVATE port_game_abi m)
  target_link_options(test_converging_sprites PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_convergingsprites_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_convergingsprites_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_convergingsprites_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME converging_sprites COMMAND test_converging_sprites)
endif()

# The three probe bytes of the particle wall probe (stale stack bytes). Keep
# particle_movePhysics only. The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_particlewallprobe_test OBJECT ../conker/src/game/Particle/ModelParticle/modelparticle.c)
  set_target_properties(game_particlewallprobe_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_particlewallprobe_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_particlewallprobe_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_particle_wall_probe tests/test_particle_wall_probe.c $<TARGET_OBJECTS:game_particlewallprobe_test>)
  target_include_directories(test_particle_wall_probe SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_particle_wall_probe PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_particle_wall_probe PRIVATE port_game_abi m)
  target_link_options(test_particle_wall_probe PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_particlewallprobe_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_particlewallprobe_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_particlewallprobe_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME particle_wall_probe COMMAND test_particle_wall_probe)
endif()

# Link the shared blood drip dispatchers and discard unrelated effects in the same source file.
add_library(game_blood_test OBJECT ../conker/src/game/Effects/Blood/blood.c)
set_target_properties(game_blood_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_blood_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_blood_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_blood_teardown tests/test_blood_teardown.c $<TARGET_OBJECTS:game_blood_test>)
target_include_directories(test_blood_teardown SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_blood_teardown PRIVATE VERSION=VERSION_US)
target_link_libraries(test_blood_teardown PRIVATE port_game_abi m)
target_link_options(test_blood_teardown PRIVATE -Wl,--gc-sections)
add_test(NAME blood_teardown COMMAND test_blood_teardown)

# The bloodKind reads. The object has the forced header of gamebuild.tsv and the link its script, as
# in the program.
add_library(game_bloodkind_test OBJECT ../conker/src/game/Effects/Blood/blood.c)
set_target_properties(game_bloodkind_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_bloodkind_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections "SHELL:-include port/bloodlayout.h")
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_bloodkind_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_blood_kind tests/test_blood_kind.c tests/blood_kind_stubs.c $<TARGET_OBJECTS:game_bloodkind_test>)
target_include_directories(test_blood_kind SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_blood_kind PRIVATE VERSION=VERSION_US)
target_link_libraries(test_blood_kind PRIVATE port_game_abi m)
if(NOT WIN32)
  # The script is a library here: porteditcheck.py reads the program's scripts from target_link_options, each one once.
  target_link_libraries(test_blood_kind PRIVATE -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld)
  target_link_options(test_blood_kind PRIVATE -Wl,--gc-sections)
  set_target_properties(test_blood_kind PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/data/bloodlayout.ld)
endif()
add_test(NAME blood_kind COMMAND test_blood_kind)

# A bank fetch without a free record: NULL in free play, the named stop in a replay. The object
# has the forced header of gamebuild.tsv and the link its script, as in the program.
add_library(game_bankfetch_test OBJECT ../conker/src/init/Audio/AudioMgr/audiomgr.c)
set_target_properties(game_bankfetch_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_bankfetch_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections "SHELL:-include port/banklayout.h")
add_executable(test_bank_fetch tests/test_bank_fetch.c src/audio/bankrecord.c $<TARGET_OBJECTS:game_bankfetch_test>)
target_include_directories(test_bank_fetch BEFORE PRIVATE include)
target_include_directories(test_bank_fetch SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_bank_fetch PRIVATE VERSION=VERSION_US)
target_link_libraries(test_bank_fetch PRIVATE port_game_abi m)
if(NOT WIN32)
  target_link_libraries(test_bank_fetch PRIVATE -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/data/banklayout.ld)
  target_link_options(test_bank_fetch PRIVATE ${PORT_TEST_LOW_LINK} -Wl,--gc-sections)
  set_target_properties(test_bank_fetch PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/data/banklayout.ld)
endif()
add_test(NAME bank_fetch COMMAND test_bank_fetch)

# The two level-load clears of pointer arrays, then the first slot update of the new level. The
# test links without PIE, so its fake heap blocks have 32-bit addresses (swarm_freeModel passes them through an s32).
# Windows and macOS images load above 4 GB, so the test is not built there.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_levelclears_test OBJECT ../conker/src/game/Swarm/SwarmReset/swarmreset.c
              ../conker/src/game/Swarm/ModelSlots/modelslots.c ../conker/src/game/Effects/HomingReset/homingreset.c)
  set_target_properties(game_levelclears_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_levelclears_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  add_executable(test_level_clears tests/test_level_clears.c $<TARGET_OBJECTS:game_levelclears_test>)
  target_include_directories(test_level_clears SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_level_clears PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_level_clears PRIVATE port_game_abi m)
  target_link_options(test_level_clears PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME level_clears COMMAND test_level_clears)
endif()

# The owner ID reads of two message handlers that get the message address in an s32 (phase 6). The test fills the
# stack before each call, so an 8-byte read of the 4-byte parameter faults at 64 bits. It links without PIE, so its
# static objects have 32-bit addresses; Windows images load above 4 GB, so the test is not built there.
if(NOT WIN32)
  add_library(game_message_owner_test OBJECT ../conker/src/game/Beam/AimedBeam/aimedbeam.c
              ../conker/src/game/Effects/FollowEffects/followeffects.c)
  set_target_properties(game_message_owner_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_message_owner_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_message_owner_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_message_owner_ids tests/test_message_owner_ids.c $<TARGET_OBJECTS:game_message_owner_test>)
  target_include_directories(test_message_owner_ids SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_message_owner_ids PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_message_owner_ids PRIVATE port_game_abi m)
  target_link_options(test_message_owner_ids PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME message_owner_ids COMMAND test_message_owner_ids)
endif()

# The chapter resource table (tasktable.c) as the chapter select page loads it: made-up slots and blocks, read at the
# 8-byte stride of RomTableEntry. It links without PIE, so its static table has a 32-bit
# address, as the game's heap does; Windows images load above 4 GB, so the test is not built there.
if(NOT WIN32)
  add_library(game_tasktable_test OBJECT ../conker/src/game/Script/TaskTable/tasktable.c)
  set_target_properties(game_tasktable_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_tasktable_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  add_executable(test_resource_table tests/test_resource_table.c $<TARGET_OBJECTS:game_tasktable_test>)
  target_include_directories(test_resource_table SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_resource_table PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_resource_table PRIVATE port_game_abi)
  target_link_options(test_resource_table PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME resource_table COMMAND test_resource_table)
endif()

# The aim check of event_fireVolley writes three floats. Keep event_fireVolley and
# event_spawnAnimProjectile only. The test's caller is x86 ELF assembly.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_timedevent_test OBJECT ../conker/src/game/Event/TimedEvent/timedevent.c)
  set_target_properties(game_timedevent_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_timedevent_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_timedevent_test PRIVATE -Wno-error=incompatible-function-pointer-types
                           -Wno-error=int-conversion)
  endif()
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # No check of globals: its table would keep every function of the file.
    target_compile_options(game_timedevent_test PRIVATE -fsanitize=address -fno-omit-frame-pointer
                           "$<IF:$<C_COMPILER_ID:Clang>,SHELL:-mllvm -asan-globals=0,SHELL:--param asan-globals=0>")
  endif()
  add_executable(test_fire_volley tests/test_fire_volley.c $<TARGET_OBJECTS:game_timedevent_test>)
  target_include_directories(test_fire_volley SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_fire_volley PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_fire_volley PRIVATE port_game_abi m)
  target_link_options(test_fire_volley PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME fire_volley COMMAND test_fire_volley)
endif()

# The hit point of collision_applyRayHit. Keep collision_applyRayHit and
# collision_applyShotPartHit only.
add_library(game_raycast_test OBJECT ../conker/src/game/Collision/RayCast/raycast.c)
set_target_properties(game_raycast_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_raycast_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  # No check of globals: its table would keep every function of the file.
  target_compile_options(game_raycast_test PRIVATE -fsanitize=address -fno-omit-frame-pointer
                         "$<IF:$<C_COMPILER_ID:Clang>,SHELL:-mllvm -asan-globals=0,SHELL:--param asan-globals=0>")
endif()
add_executable(test_tank_shot_hit tests/test_tank_shot_hit.c $<TARGET_OBJECTS:game_raycast_test>)
target_include_directories(test_tank_shot_hit SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_tank_shot_hit PRIVATE VERSION=VERSION_US)
target_link_libraries(test_tank_shot_hit PRIVATE port_game_abi m)
target_link_options(test_tank_shot_hit PRIVATE -Wl,--gc-sections)
add_test(NAME tank_shot_hit COMMAND test_tank_shot_hit)

# The platform with no model in actor_movePointWithPlatform. Keep actor_movePointWithPlatform only.
# The test gives gModelTris as an ELF alias.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_objectupdate_test OBJECT ../conker/src/game/Actor/ObjectUpdate/objectupdate.c)
  set_target_properties(game_objectupdate_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_objectupdate_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  add_executable(test_platform_tri tests/test_platform_tri.c $<TARGET_OBJECTS:game_objectupdate_test>)
  target_include_directories(test_platform_tri SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_platform_tri PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_platform_tri PRIVATE port_game_abi m)
  target_link_options(test_platform_tri PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME platform_tri COMMAND test_platform_tri)
  # The option "best model": keep actor_selectLod only, with the port's own bestmodel.c.
  add_executable(test_best_model tests/test_best_model.c src/platform/bestmodel.c $<TARGET_OBJECTS:game_objectupdate_test>)
  target_include_directories(test_best_model SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_best_model PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_best_model PRIVATE port_game_abi m)
  target_link_options(test_best_model PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME best_model_on COMMAND test_best_model on)
  add_test(NAME best_model_off COMMAND test_best_model off)
  foreach(fault RANGE 1 10) # the list GOOD, NO_FILE, ... in test_best_model.c
    add_test(NAME best_model_bad_rom_${fault} COMMAND test_best_model on ${fault})
  endforeach()
endif()

# effect_updatePathMover reads its path halves from the host-order touch words.
add_library(game_pathmover_test OBJECT ../conker/src/game/Effects/DebrisSplash/debrissplash.c)
set_target_properties(game_pathmover_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_pathmover_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_pathmover_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_path_mover tests/test_path_mover.c $<TARGET_OBJECTS:game_pathmover_test>)
target_include_directories(test_path_mover SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_path_mover PRIVATE NATIVE_PORT=1 VERSION=VERSION_US)
target_link_libraries(test_path_mover PRIVATE port_game_abi m)
target_link_options(test_path_mover PRIVATE -Wl,--gc-sections)
add_test(NAME path_mover COMMAND test_path_mover)

# The swinging world object. Keep effect_updateSwingObject only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_swingobject_test OBJECT ../conker/src/game/Effects/MaterialScroll/materialscroll.c)
  set_target_properties(game_swingobject_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_swingobject_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_swingobject_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_swing_object tests/test_swing_object.c $<TARGET_OBJECTS:game_swingobject_test>)
  target_include_directories(test_swing_object SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_swing_object PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_swing_object PRIVATE port_game_abi m)
  target_link_options(test_swing_object PRIVATE -Wl,--gc-sections)
  add_test(NAME swing_object COMMAND test_swing_object)
endif()

# The swap message of a swinging rope. Keep rope_message only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_ropemessage_test OBJECT ../conker/src/game/Rope/SwingRope/swingrope.c)
  set_target_properties(game_ropemessage_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_ropemessage_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_ropemessage_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_rope_message tests/test_rope_message.c $<TARGET_OBJECTS:game_ropemessage_test>)
  target_include_directories(test_rope_message SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_rope_message PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_rope_message PRIVATE port_game_abi m)
  target_link_options(test_rope_message PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_ropemessage_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_ropemessage_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_ropemessage_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME rope_message COMMAND test_rope_message)
endif()

# The start of the line of sight test of an attack. Keep actor_testAttack and its callees.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_attackorigin_test OBJECT ../conker/src/game/Actor/ActorMotion/actormotion.c)
  set_target_properties(game_attackorigin_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_attackorigin_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_attackorigin_test PRIVATE -Wno-error=incompatible-function-pointer-types
                           -Wno-error=int-conversion)
  endif()
  add_executable(test_attack_origin tests/test_attack_origin.c tests/attack_origin_stubs.c
                 $<TARGET_OBJECTS:game_attackorigin_test>)
  target_include_directories(test_attack_origin SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_attack_origin PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_attack_origin PRIVATE port_game_abi m)
  target_link_options(test_attack_origin PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_attackorigin_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_attackorigin_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_attackorigin_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME attack_origin COMMAND test_attack_origin)
endif()

# PARTICLE_RANDOM_FLIPS() of the game headers, as the port redefines it, draws the T flip first like IDO (ADR 0019).
add_executable(test_particle_flips tests/test_particle_flips.c)
set_target_properties(test_particle_flips PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
target_include_directories(test_particle_flips SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_particle_flips PRIVATE VERSION=VERSION_US NATIVE_PORT=1)
# The game is gnu89 without -Wpedantic, and the macro is a GNU statement expression. A source option comes after
# the -Wpedantic of port_code.
set_source_files_properties(tests/test_particle_flips.c PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
target_link_libraries(test_particle_flips PRIVATE port_game_abi)
add_test(NAME particle_flips COMMAND test_particle_flips)

# The fade-in of a screen sprite. Keep effect_updateFadeInSprite only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_fadeinsprite_test OBJECT ../conker/src/game/Effects/DelayedBurst/delayedburst.c)
  set_target_properties(game_fadeinsprite_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_fadeinsprite_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_fadeinsprite_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_fade_in_sprite tests/test_fade_in_sprite.c $<TARGET_OBJECTS:game_fadeinsprite_test>)
  target_include_directories(test_fade_in_sprite SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_fade_in_sprite PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_fade_in_sprite PRIVATE port_game_abi m)
  target_link_options(test_fade_in_sprite PRIVATE -Wl,--gc-sections)
  add_test(NAME fade_in_sprite COMMAND test_fade_in_sprite)
endif()

# Calls with missing arguments. Keep the game functions that the test calls, with its callees.
# The test calls them from i386 assembly with the cdecl convention, so it is 32-bit only. In the 64-bit build the
# missing arguments are registers.
if(NOT PORT_64BIT)
  add_library(game_missingargs_test OBJECT ../conker/src/game/Effects/Trail/MotionTrail/motiontrail.c
              ../conker/src/game/Effects/Light/light.c ../conker/src/game/Level/ZoneSpawn/zonespawn.c)
  set_target_properties(game_missingargs_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_missingargs_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_missingargs_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_missing_args tests/test_missing_args.c tests/missing_args_stubs.c
                 $<TARGET_OBJECTS:game_missingargs_test>)
  target_include_directories(test_missing_args SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_missing_args PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_missing_args PRIVATE port_game_abi m)
  target_link_options(test_missing_args PRIVATE -Wl,--gc-sections)
  add_test(NAME missing_args COMMAND test_missing_args)
endif()

# The copy of effect_spawnStatPickup. Keep the spawn of the game object, with the test's callees.
add_library(game_statcounter_test OBJECT ../conker/src/game/Effects/StatCounter/statcounter.c)
set_target_properties(game_statcounter_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_statcounter_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_statpickup tests/test_statpickup.c $<TARGET_OBJECTS:game_statcounter_test>)
target_include_directories(test_statpickup SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_statpickup PRIVATE VERSION=VERSION_US)
target_link_libraries(test_statpickup PRIVATE port_game_abi m)
target_link_options(test_statpickup PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_statcounter_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME statpickup COMMAND test_statpickup)

# The motion of a rising quad particle. Keep trail_integrateScalarMotion only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_scalarmotion_test OBJECT ../conker/src/game/Effects/Trail/LevelStream/levelstream.c)
  set_target_properties(game_scalarmotion_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_scalarmotion_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_scalarmotion_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_scalar_motion tests/test_scalar_motion.c $<TARGET_OBJECTS:game_scalarmotion_test>)
  target_include_directories(test_scalar_motion SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_scalar_motion PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_scalar_motion PRIVATE port_game_abi m)
  target_link_options(test_scalar_motion PRIVATE -Wl,--gc-sections)
  add_test(NAME scalar_motion COMMAND test_scalar_motion)
endif()

# The HUD air bubbles. Keep the bubble code of the game object, with the test's callees.
add_library(game_playeroverlay_test OBJECT ../conker/src/game/Hud/PlayerOverlay/playeroverlay.c)
set_target_properties(game_playeroverlay_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_playeroverlay_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_hud_bubbles tests/test_hud_bubbles.c $<TARGET_OBJECTS:game_playeroverlay_test>)
target_include_directories(test_hud_bubbles SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_hud_bubbles PRIVATE VERSION=VERSION_US)
target_link_libraries(test_hud_bubbles PRIVATE port_game_abi m)
target_link_options(test_hud_bubbles PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_playeroverlay_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME hud_bubbles COMMAND test_hud_bubbles)

# The data of the flamethrower controller. Keep the hit handler that stores it, the spawn that
# reads it and the alive check of the flame.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_flamecontroller_test OBJECT ../conker/src/game/Actor/MovementHit/movementhit.c
              ../conker/src/game/Effects/CharacterFlameThrower/characterflamethrower.c)
  set_target_properties(game_flamecontroller_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_flamecontroller_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_flamecontroller_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_flame_controller tests/test_flame_controller.c $<TARGET_OBJECTS:game_flamecontroller_test>)
  target_include_directories(test_flame_controller SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_flame_controller PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_flame_controller PRIVATE port_game_abi m)
  target_link_options(test_flame_controller PRIVATE -Wl,--gc-sections)
  add_test(NAME flame_controller COMMAND test_flame_controller)
endif()

# The throne room glows. Keep level_setupThroneRoom and flare_spawnGlow, with the test's spawn.
# Only the caller has the sanitizer: its frame holds the shape. The sanitizer's memcpy checks the copy of glow.c.
add_library(game_throneroom_test OBJECT ../conker/src/game/Level/LevelSetupThroneRoom/levelsetupthroneroom.c)
add_library(game_glow_test OBJECT ../conker/src/game/Flare/Glow/glow.c)
foreach(lib game_throneroom_test game_glow_test)
  set_target_properties(${lib} PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(${lib} PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden -ffunction-sections -fdata-sections)
endforeach()
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_glow_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_throne_glow tests/test_throne_glow.c $<TARGET_OBJECTS:game_throneroom_test>
               $<TARGET_OBJECTS:game_glow_test>)
target_include_directories(test_throne_glow SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_throne_glow PRIVATE VERSION=VERSION_US)
target_link_libraries(test_throne_glow PRIVATE port_game_abi m)
target_link_options(test_throne_glow PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_throneroom_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME throne_glow COMMAND test_throne_glow)

# The bone burst glows. Keep effect_spawnBoneBurst and flare_spawnGlow, with the test's spawns.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_burstglow_test OBJECT ../conker/src/game/Effects/FollowEffects/followeffects.c)
  set_target_properties(game_burstglow_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_burstglow_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_burstglow_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_burst_glow tests/test_burst_glow.c $<TARGET_OBJECTS:game_burstglow_test>
                 $<TARGET_OBJECTS:game_glow_test>)
  target_include_directories(test_burst_glow SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_burst_glow PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_burst_glow PRIVATE port_game_abi m)
  target_link_options(test_burst_glow PRIVATE -Wl,--gc-sections)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
    # Stack checks only, as for light_cycle: ASan's global metadata keeps unused functions in the link.
    target_compile_options(game_burstglow_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      target_compile_options(game_burstglow_test PRIVATE "SHELL:-mllvm -asan-globals=0")
    else()
      target_compile_options(game_burstglow_test PRIVATE "SHELL:--param asan-globals=0")
    endif()
  endif()
  add_test(NAME burst_glow COMMAND test_burst_glow)
endif()

# The tint messages of a glow. Keep the three handlers only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_tintedglow_test OBJECT ../conker/src/game/Effects/TintedObject/tintedobject.c)
  set_target_properties(game_tintedglow_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_tintedglow_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_tintedglow_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_tinted_glow tests/test_tinted_glow.c $<TARGET_OBJECTS:game_tintedglow_test>)
  target_include_directories(test_tinted_glow SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_tinted_glow PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_tinted_glow PRIVATE port_game_abi m)
  target_link_options(test_tinted_glow PRIVATE -Wl,--gc-sections)
  add_test(NAME tinted_glow COMMAND test_tinted_glow)
endif()

# The floor triangle of a sprite and of a ground hit: a packed MeshTri from the floor query and
# three native pointers give the same quad. Keep particle_layQuadOnFloor, particle_layQuadOnTri,
# shadow_getTriSlopes and effect_scatterGroundHits, with the test's floor queries and impact.
add_library(game_floortri_test OBJECT ../conker/src/game/Particle/FloorSprite/floorsprite.c
            ../conker/src/game/Shadow/BlobShadow/blobshadow.c ../conker/src/game/Effects/GroundHits/groundhits.c)
set_target_properties(game_floortri_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_floortri_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_floortri_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_floor_tri tests/test_floor_tri.c $<TARGET_OBJECTS:game_floortri_test>)
target_include_directories(test_floor_tri SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_floor_tri PRIVATE NATIVE_PORT=1 VERSION=VERSION_US)
target_link_libraries(test_floor_tri PRIVATE port_game_abi m)
target_link_options(test_floor_tri PRIVATE -Wl,--gc-sections)
add_test(NAME floor_tri COMMAND test_floor_tri)

# The owner messages of a blood strip particle. Keep effect_ownedParticleMessage only.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_ownedparticle_test OBJECT ../conker/src/game/Effects/FollowEffects/followeffects.c)
  set_target_properties(game_ownedparticle_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_ownedparticle_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_ownedparticle_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_owned_particle tests/test_owned_particle.c $<TARGET_OBJECTS:game_ownedparticle_test>)
  target_include_directories(test_owned_particle SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_owned_particle PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_owned_particle PRIVATE port_game_abi m)
  target_link_options(test_owned_particle PRIVATE -Wl,--gc-sections)
  add_test(NAME owned_particle COMMAND test_owned_particle)
endif()

# The debris burst copy. Keep particle_spawnDebrisBurst, with the test's callees.
add_library(game_burstconfigs_test OBJECT ../conker/src/game/Particle/BurstConfigs/burstconfigs.c)
set_target_properties(game_burstconfigs_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_burstconfigs_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_debris_burst tests/test_debris_burst.c $<TARGET_OBJECTS:game_burstconfigs_test>)
target_include_directories(test_debris_burst SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_debris_burst PRIVATE VERSION=VERSION_US)
target_link_libraries(test_debris_burst PRIVATE port_game_abi m)
target_link_options(test_debris_burst PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_burstconfigs_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME debris_burst COMMAND test_debris_burst)

# The buffers of the ring effect. Keep the spawn, the update and the draw. The test reads
# vertex addresses from the display list, so it links without PIE.
# The link needs --gc-sections, so the test is not built on Windows or macOS.
if(NOT WIN32 AND NOT APPLE)
  add_library(game_ringeffect_test OBJECT ../conker/src/game/Effects/RingEffect/ringeffect.c)
  set_target_properties(game_ringeffect_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
  target_compile_options(game_ringeffect_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                         -ffunction-sections -fdata-sections)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_ringeffect_test PRIVATE -Wno-error=incompatible-function-pointer-types)
  endif()
  add_executable(test_ring_effect tests/test_ring_effect.c $<TARGET_OBJECTS:game_ringeffect_test>)
  target_include_directories(test_ring_effect SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(test_ring_effect PRIVATE VERSION=VERSION_US)
  target_link_libraries(test_ring_effect PRIVATE port_game_abi m)
  target_link_options(test_ring_effect PRIVATE -no-pie -Wl,--gc-sections)
  add_test(NAME ring_effect COMMAND test_ring_effect)
endif()

# The bone-beam handler and the muzzle flash. Keep effect_boneBeamMessage only.
add_library(game_bonebeam_test OBJECT ../conker/src/game/Effects/BoneBeamParticle/bonebeamparticle.c)
set_target_properties(game_bonebeam_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_bonebeam_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_bonebeam_flash tests/test_bonebeam_flash.c $<TARGET_OBJECTS:game_bonebeam_test>)
target_include_directories(test_bonebeam_flash SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_bonebeam_flash PRIVATE VERSION=VERSION_US)
target_link_libraries(test_bonebeam_flash PRIVATE port_game_abi m)
target_link_options(test_bonebeam_flash PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_bonebeam_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME bonebeam_flash COMMAND test_bonebeam_flash)

# The light cycle copy. Keep light_createCycle and light_createEffect only.
add_library(game_lightcycle_test OBJECT ../conker/src/game/Effects/Light/light.c)
set_target_properties(game_lightcycle_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_lightcycle_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_lightcycle_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_light_cycle tests/test_light_cycle.c $<TARGET_OBJECTS:game_lightcycle_test>)
target_include_directories(test_light_cycle SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_light_cycle PRIVATE VERSION=VERSION_US)
target_link_libraries(test_light_cycle PRIVATE port_game_abi m)
target_link_options(test_light_cycle PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  # Stack checks only: ASan's global metadata keeps light.c's handler tables, and so every function, in the link.
  target_compile_options(game_lightcycle_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(game_lightcycle_test PRIVATE "SHELL:-mllvm -asan-globals=0")
  else()
    target_compile_options(game_lightcycle_test PRIVATE "SHELL:--param asan-globals=0")
  endif()
endif()
add_test(NAME light_cycle COMMAND test_light_cycle)

# The event of a bone-attached light. Keep light.c's event handlers, with the test's callees. The PE
# linker reports the undefined references of the functions that it would drop, so on Windows it leaves them unresolved.
add_library(game_lightattach_test OBJECT ../conker/src/game/Effects/Light/light.c)
set_target_properties(game_lightattach_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_lightattach_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_lightattach_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_light_attach tests/test_light_attach.c $<TARGET_OBJECTS:game_lightattach_test>)
target_include_directories(test_light_attach SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_light_attach PRIVATE VERSION=VERSION_US)
target_link_libraries(test_light_attach PRIVATE port_game_abi m)
if(WIN32)
  target_link_options(test_light_attach PRIVATE -Wl,-Xlink=-force:unresolved)
else()
  target_link_options(test_light_attach PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME light_attach COMMAND test_light_attach)

# The puff copies of a puff follower. Keep effect_updatePuffFollower only.
add_library(game_projectilepuffs_test OBJECT ../conker/src/game/Effects/ProjectilePuffs/projectilepuffs.c)
set_target_properties(game_projectilepuffs_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_projectilepuffs_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(game_projectilepuffs_test PRIVATE -Wno-error=incompatible-function-pointer-types)
endif()
add_executable(test_puff_follower tests/test_puff_follower.c $<TARGET_OBJECTS:game_projectilepuffs_test>)
target_include_directories(test_puff_follower SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_puff_follower PRIVATE NATIVE_PORT=1 VERSION=VERSION_US)
target_link_libraries(test_puff_follower PRIVATE port_game_abi m)
target_link_options(test_puff_follower PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  # No check of globals: its table would keep every function of the file.
  target_compile_options(game_projectilepuffs_test PRIVATE -fsanitize=address -fno-omit-frame-pointer
                         "$<IF:$<C_COMPILER_ID:Clang>,SHELL:-mllvm -asan-globals=0,SHELL:--param asan-globals=0>")
endif()
add_test(NAME puff_follower COMMAND test_puff_follower)

# The event 32 stop. Keep _removeEvents from the game object, with the test's two host calls.
# Hide the game symbols so Clang's sanitizer link can discard the unused sound player code.
add_library(game_sndplayer_test OBJECT ../conker/src/libultra/audio/n_sndplayer.c)
set_target_properties(game_sndplayer_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_sndplayer_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_soundtick tests/test_soundtick.c $<TARGET_OBJECTS:game_sndplayer_test>)
target_include_directories(test_soundtick SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_soundtick PRIVATE VERSION=VERSION_US)
target_link_libraries(test_soundtick PRIVATE port_game_abi)
target_link_options(test_soundtick PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_sndplayer_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME soundtick COMMAND test_soundtick)

# The icon format "#" of text_parseFormat. Keep the parser of the game object, with the test's
# allocator and the two other symbols that it names.
add_library(game_textqueue_test OBJECT ../conker/src/game/Text/TextQueue/textqueue.c)
set_target_properties(game_textqueue_test PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES "")
target_compile_options(game_textqueue_test PRIVATE ${GAME_COMMON_OPTIONS} -w -fvisibility=hidden
                       -ffunction-sections -fdata-sections)
add_executable(test_iconformat tests/test_iconformat.c $<TARGET_OBJECTS:game_textqueue_test>)
target_include_directories(test_iconformat SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_iconformat PRIVATE VERSION=VERSION_US)
target_link_libraries(test_iconformat PRIVATE port_game_abi)
target_link_options(test_iconformat PRIVATE -Wl,--gc-sections)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  target_compile_options(game_textqueue_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
endif()
add_test(NAME iconformat COMMAND test_iconformat)

# The named stop of anim_buildBoneMatrices: a skipped channel whose decode takes bits, in
# channel 0 and in channel 1 of a blend. The test defines the five handlers and port_fatal.
add_executable(test_framecheck tests/test_framecheck.c src/asm/bonematrices.c)
target_include_directories(test_framecheck BEFORE PRIVATE include)
target_include_directories(test_framecheck SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_framecheck PRIVATE VERSION=VERSION_US)
target_link_libraries(test_framecheck PRIVATE port_game_abi)
foreach(ch 0 1)
  add_test(NAME framecheck_channel${ch} COMMAND test_framecheck ${ch})
  set_tests_properties(framecheck_channel${ch} PROPERTIES
                       PASS_REGULAR_EXPRESSION "conker: check: anim_buildBoneMatrices: channel ${ch} takes")
endforeach()

# The 4 GB window of port/memory.h (port_hostPtr, port_inWindow, the register forms), with this build's PORT_H. A
# 64-bit build without PORT_WINDOW_H also checks them with the macOS layout's H (test_window_h).
add_executable(test_window tests/test_window.c)
add_test(NAME window COMMAND test_window)
if(PORT_64BIT AND NOT PORT_WINDOW_H)
  add_executable(test_window_h tests/test_window.c)
  target_compile_definitions(test_window_h PRIVATE PORT_H=0x100100000000ull)
  add_test(NAME window_h COMMAND test_window_h)
endif()

# The 64-bit build's rewrite of integer-to-pointer conversions (idorewrite.py --zext-pointers), on the forms of
# tests/zext_forms.c compiled as game code is: gnu89, no warnings, through the launcher.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND PORT_64BIT)
  add_library(zext_forms OBJECT tests/zext_forms.c)
  set_target_properties(zext_forms PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES ""
                        C_COMPILER_LAUNCHER "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py;--zext-pointers")
  target_compile_options(zext_forms PRIVATE -w)
  set_property(SOURCE tests/zext_forms.c APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py)
  add_executable(test_zext_pointers tests/test_zext_pointers.c $<TARGET_OBJECTS:zext_forms>)
  add_test(NAME zext_pointers COMMAND test_zext_pointers)
  # The counts of the rewrite in this tree's game objects against port/idoconv.txt (pointer_zexts and call_arg_zexts, or
  # the keys window_* in a tree of PORT_WINDOW_H). The 64-bit tree of port/ci.sh stops on a changed count here.
  # tests/zext_refused.c holds a division in the operand of a conversion: the rewrite must stop on it by name.
  add_test(NAME zext_pointers_refused
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py --zext-pointers ${CMAKE_C_COMPILER} -m64
                   -std=gnu89 -w -c ${CMAKE_CURRENT_SOURCE_DIR}/tests/zext_refused.c
                   -o ${CMAKE_CURRENT_BINARY_DIR}/zext_refused.o)
  set_tests_properties(zext_pointers_refused PROPERTIES WILL_FAIL ON)
  add_test(NAME zext_pointers_refused_names
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py --zext-pointers ${CMAKE_C_COMPILER} -m64
                   -std=gnu89 -w -c ${CMAKE_CURRENT_SOURCE_DIR}/tests/zext_refused.c
                   -o ${CMAKE_CURRENT_BINARY_DIR}/zext_refused.o)
  set_tests_properties(zext_pointers_refused_names PROPERTIES PASS_REGULAR_EXPRESSION "is not a chain of add.*udiv")
  add_test(NAME pointer_zexts COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/idoconvcheck.py
           --builds ${CMAKE_CURRENT_BINARY_DIR})
endif()
# The high mode of the rewrite (rules R1 to R5 and R8 of the macOS layout), on the forms of tests/high_forms.c, with
# H = 0x100100000000 and the definition table tests/high_forms_defs.json. It runs in every Linux 64-bit Clang tree:
# the rewritten forms only compare addresses, so they need no window. The Windows build is left out: the high mode has
# no stack-argument rule for its target, and PE has no __executable_start.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND PORT_64BIT AND NOT WIN32 AND NOT APPLE)
  set(HIGH_DEFS ${CMAKE_CURRENT_SOURCE_DIR}/tests/high_forms_defs.json)
  add_library(high_forms OBJECT tests/high_forms.c)
  set_target_properties(high_forms PROPERTIES C_STANDARD 90 C_EXTENSIONS ON LINK_LIBRARIES ""
                        C_COMPILER_LAUNCHER "python3;${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py;--high-pointers=0x100100000000;--defs=${HIGH_DEFS}")
  target_compile_options(high_forms PRIVATE -w)
  set_property(SOURCE tests/high_forms.c APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/idorewrite.py
               ${HIGH_DEFS})
  add_executable(test_high_pointers tests/test_high_pointers.c $<TARGET_OBJECTS:high_forms>)
  add_test(NAME high_pointers COMMAND test_high_pointers)
endif()

# A 64-bit compile of the overlay must stop at its pointer-size assert (ADR 0005), unless it is the build of
# PORT_64BIT. The test compiles without PORT_64BIT in both builds.
add_test(NAME overlay_rejects_64bit
         COMMAND ${CMAKE_C_COMPILER} -m64 -std=c11 -fsyntax-only -D_LANGUAGE_C
                 -I${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/tests/overlay_only.c)
set_tests_properties(overlay_rejects_64bit PROPERTIES PASS_REGULAR_EXPRESSION "ADR 0005")

# The sanitizers must catch these. Each test passes only if the sanitizer's report is in the output.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PORT_64BIT)
  add_executable(sanitizer_asan tests/sanitizer_asan.c)
  add_test(NAME sanitizer_catches_heap_overflow COMMAND sanitizer_asan)
  set_tests_properties(sanitizer_catches_heap_overflow PROPERTIES
                       PASS_REGULAR_EXPRESSION "AddressSanitizer: heap-buffer-overflow")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_executable(sanitizer_ubsan tests/sanitizer_ubsan.c)
  add_test(NAME sanitizer_catches_bad_shift COMMAND sanitizer_ubsan)
  set_tests_properties(sanitizer_catches_bad_shift PROPERTIES
                       PASS_REGULAR_EXPRESSION "runtime error: shift exponent")
endif()

# In the 64-bit build, the GBI macros of the SDK (gbi.h) and IO_READ store a pointer in a 32-bit word, or make one
# from it, as the game does, and Clang reports each expansion in these tests. The tests' own casts go through
# uintptr_t. The words hold the addresses whole only below 4 GB: the game memory is there, and these tests are
# linked as the program is (PORT_TEST_LOW_LINK), so their globals are there too. In a tree of PORT_WINDOW_H both are
# in the 4 GB window at PORT_H.
if(PORT_64BIT)
  set_property(SOURCE tests/test_picture.c tests/test_effect_assets.c tests/test_shadow_assets.c tests/test_romwords.c
               APPEND PROPERTY COMPILE_OPTIONS -Wno-pointer-to-int-cast -Wno-void-pointer-to-int-cast
               -Wno-int-to-pointer-cast)
endif()

function(add_picture_test_program name)
  add_executable(${name} tests/test_picture.c ${ARGN})
  target_include_directories(${name} SYSTEM PRIVATE ../conker/include)
  target_compile_definitions(${name} PRIVATE VERSION=VERSION_US)
  target_link_libraries(${name} PRIVATE port_game_abi port_platform port_host)
  target_link_options(${name} PRIVATE ${PORT_TEST_LOW_LINK})
endfunction()

add_picture_test_program(test_picture)
if(TARGET play_rdp)
  add_picture_test_program(test_picture_live $<TARGET_OBJECTS:play_rdp>)
  add_test(NAME picture_live_slots COMMAND test_picture_live live)
  add_test(NAME picture_rt64_play COMMAND test_picture_live gpu)
  add_test(NAME picture_gbi_stop COMMAND test_picture_live gbi-stop)
  add_test(NAME picture_rt64_stop COMMAND test_picture_live stop)
  add_test(NAME picture_rt64_tint COMMAND test_picture_live tint)
else()
  add_test(NAME picture_live_slots COMMAND test_picture live)
endif()
add_test(NAME picture_retained COMMAND test_picture retained)
add_test(NAME picture_fill COMMAND test_picture enabled)
add_test(NAME picture_bounds COMMAND test_picture bounds)
add_test(NAME picture_width COMMAND test_picture width)
add_test(NAME picture_environment COMMAND test_picture opaque)
add_test(NAME picture_texture COMMAND test_picture texture)
add_test(NAME picture_particle COMMAND test_picture sprite)
add_test(NAME picture_sprite_edges COMMAND test_picture z)
add_test(NAME picture_sprite_depth_delta COMMAND test_picture dz)
add_test(NAME picture_primitive COMMAND test_picture primitive)
add_test(NAME picture_hud COMMAND test_picture hud)
add_test(NAME picture_copy COMMAND test_picture copy)
add_test(NAME picture_frame_copy COMMAND test_picture frame)
add_test(NAME picture_stale COMMAND test_picture xstale)
add_test(NAME picture_stale_noise COMMAND test_picture noise)
add_test(NAME picture_unknown_texels COMMAND test_picture unknown)
add_test(NAME picture_stale_carry COMMAND test_picture k)
add_test(NAME picture_stale_carry_arm COMMAND test_picture K)
add_test(NAME picture_stale_carry_relearn COMMAND test_picture L)
set_tests_properties(picture_stale picture_stale_noise picture_unknown_texels picture_stale_carry picture_stale_carry_arm picture_stale_carry_relearn picture_retained picture_fill picture_bounds picture_width picture_environment picture_texture picture_copy picture_frame_copy picture_hud picture_primitive picture_particle picture_sprite_edges picture_sprite_depth_delta PROPERTIES ENVIRONMENT "PORT_PICTURE=1")
add_test(NAME picture_default COMMAND test_picture)
set_tests_properties(picture_default PROPERTIES ENVIRONMENT "PORT_PICTURE=0")

add_executable(test_raster_dither tests/test_raster_dither.c src/picture/raster.c src/picture/raster_mode.c)
target_compile_definitions(test_raster_dither PRIVATE PORT_NEED_ONLY=1)
target_link_libraries(test_raster_dither PRIVATE port_game_abi port_raster_threads)
add_test(NAME raster_dither_span COMMAND test_raster_dither)

add_executable(test_raster_mip_bounds tests/test_raster_mip_bounds.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_mip_bounds PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_mip_bounds COMMAND test_raster_mip_bounds)

add_executable(test_edge_slope tests/test_edge_slope.c src/picture/geometry.c)
target_link_libraries(test_edge_slope PRIVATE port_game_abi)
add_test(NAME picture_edge_slope COMMAND test_edge_slope)

add_executable(test_raster_tlut tests/test_raster_tlut.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_tlut PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_tlut COMMAND test_raster_tlut)

add_executable(test_raster_full_coverage tests/test_raster_full_coverage.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_full_coverage PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_full_coverage COMMAND test_raster_full_coverage)

add_executable(test_raster_tinted_cutout tests/test_raster_tinted_cutout.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_tinted_cutout PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_tinted_cutout COMMAND test_raster_tinted_cutout)

add_executable(test_raster_mip_antialias tests/test_raster_mip_antialias.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_mip_antialias PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_mip_antialias COMMAND test_raster_mip_antialias)

add_executable(test_modify_vertex tests/test_modify_vertex.c src/picture/geometry.c)
target_link_libraries(test_modify_vertex PRIVATE port_game_abi)
add_test(NAME picture_modify_vertex COMMAND test_modify_vertex)

add_executable(test_vertex_light tests/test_vertex_light.c src/picture/geometry.c)
target_link_libraries(test_vertex_light PRIVATE port_game_abi)
add_test(NAME picture_vertex_light COMMAND test_vertex_light)

add_executable(test_ucode_load tests/test_ucode_load.c src/picture/geometry.c)
target_link_libraries(test_ucode_load PRIVATE port_game_abi)
add_test(NAME picture_ucode_load COMMAND test_ucode_load)

add_executable(test_raster_corpus tests/test_raster_corpus.c src/picture/raster.c src/picture/raster_mode.c)
target_link_libraries(test_raster_corpus PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_corpus COMMAND test_raster_corpus ${CMAKE_CURRENT_SOURCE_DIR}/tests/raster_corpus.tsv)

add_executable(test_raster_table tests/test_raster_table.c src/picture/raster.c src/picture/raster_mode.c src/picture/picture_texture.c)
target_include_directories(test_raster_table SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_raster_table PRIVATE VERSION=VERSION_US PORT_NEED_ONLY=1)
target_link_libraries(test_raster_table PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_raster_table COMMAND test_raster_table ${CMAKE_CURRENT_SOURCE_DIR}/tests/raster_corpus.tsv
         ${CMAKE_CURRENT_SOURCE_DIR}/tests/raster_table.tsv)

# The texture rectangles of picture_sprite.c against the reference RDP (rect_table.tsv).
add_executable(test_rect_table tests/test_rect_table.c src/picture/picture_sprite.c src/picture/picture_texture.c src/picture/raster.c src/picture/raster_mode.c)
target_include_directories(test_rect_table SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_rect_table PRIVATE VERSION=VERSION_US PORT_NEED_ONLY=1)
target_link_libraries(test_rect_table PRIVATE port_game_abi port_raster_threads)
add_test(NAME picture_rect_table COMMAND test_rect_table ${CMAKE_CURRENT_SOURCE_DIR}/tests/rect_table.tsv)

# Development replay: the switch, the rejections that it draws past, the marks and the report.
add_executable(test_devreplay tests/test_devreplay.c src/replay/devreplay.c src/picture/raster.c src/picture/raster_mode.c)
target_include_directories(test_devreplay BEFORE PRIVATE include)
target_link_libraries(test_devreplay PRIVATE port_game_abi port_host port_raster_threads)
add_test(NAME devreplay COMMAND test_devreplay)

# The picture check: the hash, the record bytes and the switch of PORT_PICTURE_HASH.
add_executable(test_picturehash tests/test_picturehash.c src/replay/picturehash.c)
target_include_directories(test_picturehash BEFORE PRIVATE include)
target_link_libraries(test_picturehash PRIVATE port_game_abi port_host)
add_test(NAME picturehash COMMAND test_picturehash)
# The fixed heap bytes of the long picture check, with the option off and on.
add_executable(test_picturefixed tests/test_picturefixed.c src/replay/picturefixed.c src/replay/picturehash.c)
target_include_directories(test_picturefixed BEFORE PRIVATE include)
target_include_directories(test_picturefixed SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_picturefixed PRIVATE VERSION=VERSION_US)
target_link_libraries(test_picturefixed PRIVATE port_game_abi port_host)
# Off unless both variables are set: PORT_PICTURE=1 alone is on in every AV replay and must not switch it on.
add_test(NAME picturefixed COMMAND test_picturefixed)
add_test(NAME picturefixed_picture_only COMMAND test_picturefixed)
add_test(NAME picturefixed_hash_only COMMAND test_picturefixed)
add_test(NAME picturefixed_on COMMAND test_picturefixed on)
set_tests_properties(picturefixed PROPERTIES ENVIRONMENT_MODIFICATION
                     "PORT_PICTURE_HASH=unset:;PORT_PICTURE=unset:")
set_tests_properties(picturefixed_picture_only PROPERTIES ENVIRONMENT_MODIFICATION
                     "PORT_PICTURE_HASH=unset:;PORT_PICTURE=set:1")
set_tests_properties(picturefixed_hash_only PROPERTIES ENVIRONMENT_MODIFICATION
                     "PORT_PICTURE_HASH=set:test_picturefixed.bin;PORT_PICTURE=unset:")
set_tests_properties(picturefixed_on PROPERTIES ENVIRONMENT_MODIFICATION
                     "PORT_PICTURE_HASH=set:test_picturefixed.bin;PORT_PICTURE=set:1")

# Stale picture memory: the map, the decoder, and the trap on pages of the test's own.
add_executable(test_stale tests/test_stale.c)
target_include_directories(test_stale BEFORE PRIVATE include)
target_link_libraries(test_stale PRIVATE port_host)
add_test(NAME stale COMMAND test_stale)

add_executable(test_texture_rgba tests/test_texture_rgba.c src/picture/picture_texture.c)
target_include_directories(test_texture_rgba SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_texture_rgba PRIVATE VERSION=VERSION_US)
target_link_libraries(test_texture_rgba PRIVATE port_game_abi)
add_test(NAME picture_texture_rgba COMMAND test_texture_rgba)

add_executable(test_picture_shadow tests/test_picture_shadow.c src/picture/picture_shadow.c src/picture/picture_texture.c)
target_include_directories(test_picture_shadow SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_picture_shadow PRIVATE VERSION=VERSION_US)
target_link_libraries(test_picture_shadow PRIVATE port_game_abi)
add_test(NAME picture_shadow COMMAND test_picture_shadow)

add_executable(test_effect_assets tests/test_effect_assets.c src/picture/picture_effect_assets.c)
target_include_directories(test_effect_assets SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_effect_assets PRIVATE VERSION=VERSION_US)
target_link_libraries(test_effect_assets PRIVATE port_game_abi)
# Linked as the program is (ADR 0012): the private lists of the test are linked data above 8 MiB.
target_link_options(test_effect_assets PRIVATE ${PORT_LOW_LINK})
add_test(NAME picture_effect_assets COMMAND test_effect_assets)
# The extents of the linked display lists in the asset tables against the program's symbol sizes.
# Clang's address sanitizer adds a red zone to each global and counts it in the symbol's size, so the symbol sizes of
# a Clang Debug build are not the lists' sizes. The other three builds check them.
if(NOT (CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_BUILD_TYPE STREQUAL "Debug"))
  add_test(NAME picture_asset_sizes COMMAND python3 -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/picture_asset_sizes.py
           $<TARGET_FILE:conker> ${CMAKE_CURRENT_SOURCE_DIR}/src/picture/picture_assets.c
           ${CMAKE_CURRENT_SOURCE_DIR}/src/picture/picture_effect_assets.c)
endif()

add_executable(test_shadow_assets tests/test_shadow_assets.c src/picture/picture_shadow_assets.c)
target_include_directories(test_shadow_assets SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_shadow_assets PRIVATE VERSION=VERSION_US)
target_link_libraries(test_shadow_assets PRIVATE port_game_abi)
target_link_options(test_shadow_assets PRIVATE ${PORT_TEST_LOW_LINK})
add_test(NAME picture_shadow_assets COMMAND test_shadow_assets)

add_executable(test_oracleenv tests/test_oracleenv.c)
target_include_directories(test_oracleenv BEFORE PRIVATE include)
target_link_libraries(test_oracleenv PRIVATE port_host)
add_test(NAME oracle_environment COMMAND test_oracleenv)
# The strict replay checks each EEPROM read against the recording, so a missing or wrong seed stops by name.
add_executable(test_oracle_eeprom tests/test_oracle_eeprom.c src/replay/devreplay.c)
target_include_directories(test_oracle_eeprom BEFORE PRIVATE include)
target_include_directories(test_oracle_eeprom SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_oracle_eeprom PRIVATE VERSION=VERSION_US)
target_link_libraries(test_oracle_eeprom PRIVATE port_game_abi port_host)
add_test(NAME oracle_eeprom COMMAND test_oracle_eeprom)
# A VALUE 5 read whose pinned audio_playSound came before a dispatch that the record counts runs in two steps.
add_executable(test_oracle_startvoice tests/test_oracle_startvoice.c src/replay/devreplay.c src/replay/movieversion.c)
target_include_directories(test_oracle_startvoice BEFORE PRIVATE include)
target_include_directories(test_oracle_startvoice SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_oracle_startvoice PRIVATE VERSION=VERSION_US)
target_link_libraries(test_oracle_startvoice PRIVATE port_game_abi port_host)
add_test(NAME oracle_startvoice COMMAND test_oracle_startvoice)
# Two MP3 startups before one main-thread record replay in the measured order (seg11, logic frame 21,915).
add_executable(test_oracle_mp3startups tests/test_oracle_mp3startups.c src/replay/devreplay.c)
target_include_directories(test_oracle_mp3startups BEFORE PRIVATE include)
target_include_directories(test_oracle_mp3startups SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_oracle_mp3startups PRIVATE VERSION=VERSION_US)
target_link_libraries(test_oracle_mp3startups PRIVATE port_game_abi port_host)
add_test(NAME oracle_mp3startups COMMAND test_oracle_mp3startups)

add_executable(test_sequence_start tests/test_sequence_start.c)
target_include_directories(test_sequence_start BEFORE PRIVATE include)
target_include_directories(test_sequence_start SYSTEM PRIVATE ../conker/include)
target_compile_definitions(test_sequence_start PRIVATE VERSION=VERSION_US)
target_link_libraries(test_sequence_start PRIVATE port_game_abi)
add_test(NAME sequence_start COMMAND test_sequence_start)

# The Windows build (phase 7): the tests that do not build for Windows yet are not built, and CTest lists them as
# disabled:
# - POSIX in the test itself: fork and waitpid (sys/wait.h), mmap (sys/mman.h), Unix sockets, setenv;
# - one game object linked with -Wl,--gc-sections: ELF linkers drop the unused functions and their undefined
#   references, and the PE linker reports the references before it drops anything;
# - _end, which only the program defines on Windows (port/tools/coffsyms.py);
# - symbol sizes (nm -S), which COFF does not record (picture_asset_sizes).
if(WIN32)
  set(PORT_WIN_UNBUILT equiv_runner test_aifrequency test_convert test_floor_tri test_picture
      test_oracle_eeprom test_oracle_startvoice test_oracle_mp3startups test_oracleenv
      test_blood_teardown test_blood_kind test_bank_fetch test_debris_burst test_bonebeam_flash test_light_cycle test_puff_follower test_hud_bubbles test_iconformat test_path_mover test_soundtick
      test_statpickup test_swarm_script test_swarm_targets test_tank_shot_hit test_throne_glow test_effect_assets)
  set_target_properties(${PORT_WIN_UNBUILT} PROPERTIES EXCLUDE_FROM_ALL ON)
  set_tests_properties(equiv equiv_replay equiv_jobs equiv_flush aifrequency convert floor_tri oracle_eeprom
                       oracle_startvoice oracle_mp3startups oracle_environment blood_teardown blood_kind bank_fetch debris_burst bonebeam_flash light_cycle puff_follower hud_bubbles
                       iconformat path_mover soundtick statpickup swarm_script swarm_targets tank_shot_hit throne_glow
                       picture_effect_assets picture_live_slots picture_retained picture_fill picture_bounds
                       picture_width picture_environment picture_texture picture_particle picture_sprite_edges
                       picture_sprite_depth_delta picture_primitive picture_hud picture_copy picture_frame_copy
                       picture_stale picture_stale_noise picture_unknown_texels picture_stale_carry
                       picture_stale_carry_arm picture_stale_carry_relearn picture_default picture_asset_sizes
                       PROPERTIES DISABLED ON)
endif()
