cmake_minimum_required(VERSION 3.16)
project(SlopranoFront LANGUAGES CXX)

find_package(SDL2 CONFIG REQUIRED)
find_package(Threads REQUIRED)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Werror)
if(WIN32)
    add_compile_definitions(SDL_MAIN_HANDLED NOMINMAX WIN32_LEAN_AND_MEAN)
    add_link_options(-static)
endif()

add_library(imgui STATIC
    ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
    ${IMGUI}/backends/imgui_impl_sdl2.cpp ${IMGUI}/backends/imgui_impl_sdlrenderer2.cpp)
target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends)
# The menu font of menu_font.h takes the place of the built-in font.
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_DEFAULT_FONT)
include(menu_font.cmake)
sloprano64_menu_font(menu_font ${IMGUI})
target_link_libraries(imgui PUBLIC SDL2::SDL2-static)

add_library(front_settings STATIC options.cpp settings.cpp)
target_include_directories(front_settings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(front_window STATIC window.cpp menu.cpp game_menu.cpp panel.cpp control.cpp ${menu_font})
target_include_directories(front_window PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(front_window PUBLIC imgui front_settings)
# The file dialog for the player's ROM. Windows has it in its system DLLs. Linux loads GTK 3 only when the dialog opens.
add_library(front_rom STATIC rom_dialog.cpp)
target_include_directories(front_rom PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
    target_link_libraries(front_rom PUBLIC comdlg32 ole32 shell32)
else()
    target_link_libraries(front_rom PUBLIC ${CMAKE_DL_LIBS})
endif()
add_executable(presenter presenter.cpp)
target_link_libraries(presenter PRIVATE front_window front_rom Threads::Threads)
# The program icon (window_icon.h): a resource of presenter.exe on Windows, the bytes of the window's icon elsewhere.
include(window_icon.cmake)
if(WIN32)
    sloprano64_icon_resource(icon_resource)
    target_sources(presenter PRIVATE ${icon_resource})
else()
    sloprano64_icon_source(icon_source)
    target_sources(front_window PRIVATE ${icon_source})
endif()

enable_testing()
add_executable(settings_test tests/settings_test.cpp)
target_link_libraries(settings_test PRIVATE front_settings)
configure_file(tests/nondefaults.ini nondefaults.ini COPYONLY)
add_test(NAME settings COMMAND settings_test nondefaults.ini)
add_executable(rom_dialog_test tests/rom_dialog_test.cpp)
target_link_libraries(rom_dialog_test PRIVATE front_rom)
add_test(NAME rom_dialog COMMAND rom_dialog_test "Jörg 日本")
set_tests_properties(rom_dialog PROPERTIES TIMEOUT 60)
add_executable(frame_rate_test tests/frame_rate_test.cpp)
target_include_directories(frame_rate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME frame_rate COMMAND frame_rate_test)
add_executable(monitor_test tests/monitor_test.cpp)
target_include_directories(monitor_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(monitor_test PRIVATE SDL2::SDL2-static Threads::Threads)
add_test(NAME monitor COMMAND monitor_test)
add_executable(panel_test tests/panel_test.cpp)
target_link_libraries(panel_test PRIVATE front_window)
add_test(NAME panel COMMAND panel_test)
add_executable(game_menu_test tests/game_menu_test.cpp)
target_link_libraries(game_menu_test PRIVATE front_window)
add_test(NAME game_menu COMMAND game_menu_test)
add_executable(menu_channel_test tests/menu_channel_test.cpp)
target_link_libraries(menu_channel_test PRIVATE front_window Threads::Threads)
add_test(NAME menu_channel COMMAND menu_channel_test)
add_executable(window_test tests/window_test.cpp)
target_link_libraries(window_test PRIVATE front_window)
if(WIN32)
    # COFF lacks --wrap. Compile a test copy of the backend with just these calls redirected.
    target_sources(window_test PRIVATE ${IMGUI}/backends/imgui_impl_sdl2.cpp)
    target_compile_definitions(window_test PRIVATE SDL_GameControllerGetButton=__wrap_SDL_GameControllerGetButton
                                                   SDL_GameControllerGetAxis=__wrap_SDL_GameControllerGetAxis
                                                   SDL_NumJoysticks=__wrap_SDL_NumJoysticks
                                                   SDL_IsGameController=__wrap_SDL_IsGameController
                                                   SDL_GameControllerOpen=__wrap_SDL_GameControllerOpen
                                                   SDL_GameControllerClose=__wrap_SDL_GameControllerClose)
    target_link_libraries(window_test PRIVATE Threads::Threads)
else()
    target_link_options(window_test PRIVATE -Wl,--wrap=SDL_GameControllerGetButton,--wrap=SDL_GameControllerGetAxis
                        -Wl,--wrap=SDL_NumJoysticks,--wrap=SDL_IsGameController
                        -Wl,--wrap=SDL_GameControllerOpen,--wrap=SDL_GameControllerClose)
endif()
add_test(NAME window COMMAND window_test)
# It waits for fixed times, about 5 s in all. A busy machine and the start of Wine take longer.
set_tests_properties(window PROPERTIES ENVIRONMENT SDL_VIDEODRIVER=dummy TIMEOUT 60)
if(NOT WIN32)
    # No desktop and no wish for a video driver: the presenter must end with an error. SDL also looks for a Wayland
    # socket in XDG_RUNTIME_DIR. The settings are of this folder: a relative XDG_CONFIG_HOME does not count.
    add_test(NAME no_desktop COMMAND env -u DISPLAY -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u XDG_RUNTIME_DIR
             XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/no_desktop sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/no_desktop.sh
             $<TARGET_FILE:presenter>)
    set_tests_properties(no_desktop PROPERTIES TIMEOUT 60)
endif()
sloprano64_menu_font_test(${IMGUI} ${menu_font})
add_test(NAME menu_font COMMAND menu_font_test)
