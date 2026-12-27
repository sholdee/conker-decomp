# The sound: the helper's Player and its channel loops join launcher_core. They have no SDL. The SDL
# audio queue is in launcher_sdl_audio, built only where a static SDL 2 is found (port/launcher/sdl/build.sh, Linux and
# Windows). The test compares the native answers with Python's (tools/live_audio.py), which
# audio_reference.py writes at build time.
target_sources(launcher_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/audio.cpp ${CMAKE_CURRENT_SOURCE_DIR}/run.cpp)

if(BUILD_TESTING)  # OFF: no Python, and the comparison shows as not run
    find_package(Python3 COMPONENTS Interpreter)
endif()
configure_file(tests/script.txt audio_script.txt COPYONLY)
add_executable(audio_trace tests/audio_trace.cpp)
target_link_libraries(audio_trace PRIVATE launcher_core)
if(BUILD_TESTING AND Python3_FOUND)
    add_custom_command(OUTPUT audio_python.txt
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_reference.py
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/script.txt ${CMAKE_CURRENT_BINARY_DIR}/audio_python.txt
        DEPENDS tests/audio_reference.py tests/script.txt ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/live_audio.py
        COMMENT "Python's answers to the sound script")
    add_custom_target(audio_python ALL DEPENDS audio_python.txt)
    add_test(NAME audio_python_equal COMMAND audio_trace audio_script.txt audio_python.txt
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
else()
    # Shown as not run: without Python there is nothing to compare with.
    add_test(NAME audio_python_equal COMMAND audio_trace audio_script.txt audio_python.txt)
    set_tests_properties(audio_python_equal PROPERTIES DISABLED ON)
endif()
if(WIN32)
    set_tests_properties(audio_python_equal PROPERTIES TIMEOUT 120)
endif()
if(NOT WIN32)
    # A game that ends before it reads the helper's last answer: ECONNRESET, which a Windows pipe does not have.
    add_executable(audio_reset tests/audio_reset.cpp)
    target_link_libraries(audio_reset PRIVATE launcher_core)
    add_test(NAME audio_reset COMMAND audio_reset)
endif()

find_package(SDL2 CONFIG QUIET)
if(TARGET SDL2::SDL2-static)
    add_library(launcher_sdl_audio STATIC sdl_audio.cpp)
    target_link_libraries(launcher_sdl_audio PUBLIC launcher_core SDL2::SDL2-static)
    if(WIN32)
        target_compile_definitions(launcher_sdl_audio PUBLIC SDL_MAIN_HANDLED)
    endif()
    # The helper as a program: tests/helper_test.py runs the same cases on it and on live_audio.py, and compares
    # the samples that reach SDL's disk driver (port/launcher/sdl/build.sh, also with Windows Python under Wine).
    add_executable(audio_helper tests/audio_helper_main.cpp)
    target_link_libraries(audio_helper PRIVATE launcher_sdl_audio)
endif()
