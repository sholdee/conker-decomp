# The font of the menu (menu_font.h), for the CMake projects that build Dear ImGui: port/front (presenter) and RT64
# (port/rt64/patches/03-build.patch: conker-gpu, conker-live and conker-gbi-probe).
#
# sloprano64_menu_font(VAR IMGUI): VAR names the C++ sources that give addMenuFont(). IMGUI is the folder of Dear ImGui.
# menu_font.py takes the font from its imgui_draw.cpp.
# sloprano64_menu_font_test(IMGUI FONT...): the program menu_font_test, which compares the sources FONT with the built-in
# font. It compiles ImGui again with that font, which the programs leave out (IMGUI_DISABLE_DEFAULT_FONT).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SLOPRANO64_FRONT "${CMAKE_CURRENT_LIST_DIR}")

function(sloprano64_menu_font var imgui)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/sloprano64_menu_font.cpp")
    set(script "${SLOPRANO64_FRONT}/menu_font.py")
    add_custom_command(OUTPUT "${out}" COMMAND ${Python3_EXECUTABLE} -B "${script}" "${imgui}/imgui_draw.cpp" "${out}"
                       DEPENDS "${script}" "${imgui}/imgui_draw.cpp" VERBATIM)
    set(${var} "${SLOPRANO64_FRONT}/menu_font.cpp" "${out}" PARENT_SCOPE)
endfunction()

function(sloprano64_menu_font_test imgui)
    add_executable(menu_font_test "${SLOPRANO64_FRONT}/tests/menu_font_test.cpp" ${ARGN} "${imgui}/imgui.cpp"
                   "${imgui}/imgui_draw.cpp" "${imgui}/imgui_tables.cpp" "${imgui}/imgui_widgets.cpp")
    target_include_directories(menu_font_test PRIVATE "${SLOPRANO64_FRONT}" "${imgui}")
    if(WIN32)
        target_link_libraries(menu_font_test PRIVATE imm32 dwmapi gdi32)
    endif()
endfunction()
