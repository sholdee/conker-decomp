# The controller: the map, the reconnect and the held-button mask join launcher_core. They have no SDL.
# The SDL calls are in launcher_sdl_input, built only where a static SDL 2 is found (port/launcher/sdl/build.sh,
# Linux and Windows). The test compares the native answers with Python's (live_movie.py, front_control.py), which
# pad_reference.py writes at build time.
target_sources(launcher_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pad.cpp ${CMAKE_CURRENT_SOURCE_DIR}/keyboard.cpp
                                     ${CMAKE_CURRENT_SOURCE_DIR}/controls.cpp)

if(BUILD_TESTING)  # OFF: no Python, and the comparison shows as not run
    find_package(Python3 COMPONENTS Interpreter)
endif()
configure_file(tests/cases.txt pad_cases.txt COPYONLY)
add_executable(pad_trace tests/pad_trace.cpp)
target_link_libraries(pad_trace PRIVATE launcher_core)
if(BUILD_TESTING AND Python3_FOUND)
    set(tools ${CMAKE_CURRENT_SOURCE_DIR}/../../tools)
    set(oracle ${CMAKE_CURRENT_SOURCE_DIR}/../../oracle)
    add_custom_command(OUTPUT pad_python.txt
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/pad_reference.py
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/cases.txt ${CMAKE_CURRENT_BINARY_DIR}/pad_python.txt
        DEPENDS tests/pad_reference.py tests/cases.txt ${oracle}/live_movie.py ${tools}/front_control.py
        COMMENT "Python's answers to the controller cases")
    add_custom_target(pad_python ALL DEPENDS pad_python.txt)
    add_test(NAME pad_python_equal COMMAND pad_trace pad_cases.txt pad_python.txt
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
else()
    # Shown as not run: without Python there is nothing to compare with.
    add_test(NAME pad_python_equal COMMAND pad_trace pad_cases.txt pad_python.txt)
    set_tests_properties(pad_python_equal PROPERTIES DISABLED ON)
endif()
if(WIN32)
    set_tests_properties(pad_python_equal PROPERTIES TIMEOUT 120)
endif()

# The order in which PadPorts places the controllers, with a stand-in for SDL's instance numbers and XInput's slots.
add_executable(ports_test tests/ports_test.cpp)
target_link_libraries(ports_test PRIVATE launcher_core)
add_test(NAME pad_ports_order COMMAND ports_test)
if(WIN32)
    set_tests_properties(pad_ports_order PROPERTIES TIMEOUT 120)
endif()

find_package(SDL2 CONFIG QUIET)
if(TARGET SDL2::SDL2-static)
    add_library(launcher_sdl_input STATIC sdl_pad.cpp)
    target_link_libraries(launcher_sdl_input PUBLIC launcher_core SDL2::SDL2-static)
    if(WIN32)
        target_compile_definitions(launcher_sdl_input PUBLIC SDL_MAIN_HANDLED)
    endif()
    # The SDL shell with SDL's virtual game controller: the script's "expect" lines check the native words.
    # tests/sdl_pad_compare.py runs the same script through Python's Xbox and ReconnectingPad with a shared SDL 2 and
    # compares the two outputs (port/launcher/sdl/build.sh). SDL builds the virtual joystick only with HIDAPI, which
    # the launcher's own SDL leaves out: with that SDL the test shows as not run, and build.sh runs it in a second
    # tree with the test SDL /opt/sdl2-virtual.
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES SDL2::SDL2-static)
    check_cxx_source_compiles("#include <SDL.h>
#ifndef SDL_JOYSTICK_VIRTUAL
#error no virtual joystick
#endif
int main(int, char **) { return 0; }" LAUNCHER_SDL_VIRTUAL_JOYSTICK)
    unset(CMAKE_REQUIRED_LIBRARIES)
    add_executable(sdl_pad_test tests/sdl_pad_test.cpp)
    target_link_libraries(sdl_pad_test PRIVATE launcher_sdl_input)
    configure_file(tests/virtual.txt pad_virtual.txt COPYONLY)
    add_test(NAME sdl_pad_virtual COMMAND sdl_pad_test pad_virtual.txt WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(sdl_pad_virtual PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
                         TIMEOUT 120)
    if(NOT LAUNCHER_SDL_VIRTUAL_JOYSTICK)
        set_tests_properties(sdl_pad_virtual PROPERTIES DISABLED ON)
    else()
        # Four controllers, one per port: native only, with the same virtual controllers. Only the tree of
        # the test SDL has it, so the launcher step's shipped-SDL tree lists no disabled test of its own.
        configure_file(tests/ports.txt pad_ports.txt COPYONLY)
        add_test(NAME sdl_pad_ports COMMAND sdl_pad_test pad_ports.txt WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(sdl_pad_ports PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
                             TIMEOUT 120)
        # A controller that comes back to its port while port 1 is empty.
        configure_file(tests/ports_return.txt pad_ports_return.txt COPYONLY)
        add_test(NAME sdl_pad_ports_return COMMAND sdl_pad_test pad_ports_return.txt
                 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(sdl_pad_ports_return PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
                             TIMEOUT 120)
    endif()
    # With the SDL that the launcher ships, also on Windows: no controller attached.
    configure_file(tests/nodevice.txt pad_nodevice.txt COPYONLY)
    add_test(NAME sdl_pad_nodevice COMMAND sdl_pad_test pad_nodevice.txt
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(sdl_pad_nodevice PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
                         TIMEOUT 120)
endif()
