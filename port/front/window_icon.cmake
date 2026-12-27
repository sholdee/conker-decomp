# The program icon, the .ico (port/package/icon/README.md), for the CMake projects of the programs that open a
# window: port/front (presenter), port/launcher (sloprano64), RT64 (port/rt64/patches/03-build.patch: conker-gpu, conker-live and
# conker-gbi-probe) and the game (port/CMakeLists.txt: conker-play, with its own port/src/play/win32-play.rc).
#
# sloprano64_icon_source(VAR): for systems without program resources (Linux). VAR names a C++ source with the bytes of
# the .ico as sloprano64Ico and sloprano64IcoSize (window_icon.h). CMake reads the file when it configures the build,
# so the repository holds the icon only once. The source changes only when the .ico changes.
# sloprano64_icon_resource(VAR): for Windows. VAR names an object with resource ICON 1 from window_icon.rc. windres
# runs as for port/src/platform/win32.rc, as a custom command, so the C and C++ options of the target do not reach it.
set(SLOPRANO64_ICO "${CMAKE_CURRENT_LIST_DIR}/../package/icon/Sloprano64.ico")
set(SLOPRANO64_ICON_RC "${CMAKE_CURRENT_LIST_DIR}/window_icon.rc")

function(sloprano64_icon_source var)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/sloprano64_ico.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SLOPRANO64_ICO}")
    file(READ "${SLOPRANO64_ICO}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    file(WRITE "${out}.new"
         "// Made by port/front/window_icon.cmake from port/package/icon/Sloprano64.ico.\n#include <cstddef>\n"
         "extern const unsigned char sloprano64Ico[] = {${bytes}};\n"
         "extern const std::size_t sloprano64IcoSize = sizeof(sloprano64Ico);\n")
    configure_file("${out}.new" "${out}" COPYONLY)
    set(${var} "${out}" PARENT_SCOPE)
endfunction()

function(sloprano64_icon_resource var)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/window_icon.o")
    get_filename_component(dir "${SLOPRANO64_ICON_RC}" DIRECTORY)
    add_custom_command(OUTPUT "${out}" COMMAND ${CMAKE_RC_COMPILER} window_icon.rc "${out}" WORKING_DIRECTORY "${dir}"
                       DEPENDS "${SLOPRANO64_ICON_RC}" "${SLOPRANO64_ICO}" VERBATIM)
    set(${var} "${out}" PARENT_SCOPE)
endfunction()
