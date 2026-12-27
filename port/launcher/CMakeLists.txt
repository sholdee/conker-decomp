# The native launcher's core library (no Python in the player packages). It is a project of its own, apart
# from the game build in port/CMakeLists.txt, so that it changes no gated program. port/ci.sh builds it and runs its
# tests (step "launcher"). The Windows build uses port/toolchain/windows/x86_64-w64-mingw32.cmake, and ctest runs
# the tests under Wine.
cmake_minimum_required(VERSION 3.16)
project(SlopranoLauncher LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(-Wall -Wextra -Werror)
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    add_link_options(-static)
endif()

add_library(launcher_core STATIC
    src/sha.cpp
    src/float_text.cpp
    src/json.cpp
    src/look.cpp
    src/movie.cpp
    src/session_signals.cpp
    src/crash.cpp)
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(launcher_core PUBLIC advapi32)  # the owner-only folder of a new session
endif()
# OFF builds the library and the tests that need no Python.
option(BUILD_TESTING "Build the tests that compare with Python" ON)

enable_testing()
add_subdirectory(paths)
add_subdirectory(save)
add_subdirectory(proc)
add_subdirectory(input)
add_subdirectory(audio)
add_subdirectory(start)
add_subdirectory(packs)
add_subdirectory(play)
add_executable(sha_test tests/sha_test.cpp)
target_link_libraries(sha_test PRIVATE launcher_core)
add_test(NAME sha COMMAND sha_test)
if(WIN32)
    # Wine starts slowly on a busy machine.
    set_tests_properties(sha PROPERTIES TIMEOUT 120)
endif()

# The session core: fixed answers, then the byte comparison with Python play and native_movie.py.
add_executable(core_test tests/core_test.cpp)
target_link_libraries(core_test PRIVATE launcher_core)
add_test(NAME core COMMAND core_test)
# The journal's queue (launcher/movie.h RecordJournal) on a slow disk, and its write errors.
add_executable(journal_test tests/journal_test.cpp)
target_link_libraries(journal_test PRIVATE launcher_core)
add_test(NAME journal COMMAND journal_test WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# Alone: it measures how long each boundary takes.
set_tests_properties(journal PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)
# The session's signals when their thread cannot start. The Mac has no call that makes every thread start fail.
if(NOT APPLE)
    add_executable(session_thread_test tests/session_thread_test.cpp)
    target_link_libraries(session_thread_test PRIVATE launcher_core)
    add_test(NAME session_thread COMMAND session_thread_test)
    set_tests_properties(session_thread PROPERTIES TIMEOUT 120)
endif()
# The journal's signal state under ThreadSanitizer, where the compiler has it (Linux Clang): its own build of the
# library's sources. Not registered without ThreadSanitizer.
if(NOT WIN32)
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS -fsanitize=thread)
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=thread)
    check_cxx_source_compiles("int main() { return 0; }" LAUNCHER_HAS_TSAN)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(LAUNCHER_HAS_TSAN)
        find_package(Threads REQUIRED)
        add_library(launcher_journal_tsan STATIC src/sha.cpp src/float_text.cpp src/json.cpp src/look.cpp src/movie.cpp
                    src/session_signals.cpp save/player_save.cpp save/files.cpp paths/paths.cpp)
        target_include_directories(launcher_journal_tsan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                                   ${CMAKE_CURRENT_SOURCE_DIR}/save/include ${CMAKE_CURRENT_SOURCE_DIR}/paths/include)
        target_link_libraries(launcher_journal_tsan PUBLIC Threads::Threads)
        target_compile_options(launcher_journal_tsan PUBLIC -fsanitize=thread -g)
        target_link_options(launcher_journal_tsan PUBLIC -fsanitize=thread)
        add_executable(journal_race tests/journal_race.cpp)
        target_link_libraries(journal_race PRIVATE launcher_journal_tsan)
        add_test(NAME journal_race COMMAND journal_race WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(journal_race PROPERTIES TIMEOUT 300
                             ENVIRONMENT "TSAN_OPTIONS=exitcode=66:report_signal_unsafe=0")
    endif()
endif()
# The crash report's parts (launcher/crash.h): statuses, the game's last lines, the facts file and the report's place.
add_executable(crash_test tests/crash_test.cpp)
target_link_libraries(crash_test PRIVATE launcher_core)
add_test(NAME crash COMMAND crash_test ${CMAKE_CURRENT_BINARY_DIR}/crash-test)
if(UNIX AND NOT APPLE)
    # The same test, not PIE: a release build of the game may be built so, and its frames have another form.
    add_executable(crash_test_nopie tests/crash_test.cpp)
    target_link_libraries(crash_test_nopie PRIVATE launcher_core)
    target_compile_options(crash_test_nopie PRIVATE -fno-pie)
    target_link_options(crash_test_nopie PRIVATE -no-pie)
    add_test(NAME crash_nopie COMMAND crash_test_nopie ${CMAKE_CURRENT_BINARY_DIR}/crash-test-nopie)
endif()
if(WIN32)
    set_tests_properties(crash PROPERTIES TIMEOUT 120)
endif()
add_executable(core_probe tests/core_probe.cpp)
target_link_libraries(core_probe PRIVATE launcher_core)
# The comparison runs Python on the build machine, and the probe under the emulator of a cross build (Wine).
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(name hashes floats json movie recovery session)
        add_test(NAME python_${name}
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_python.py ${name}
                         ${CMAKE_CURRENT_BINARY_DIR}/compare-${name} $<TARGET_FILE:core_probe>
                         ${CMAKE_CROSSCOMPILING_EMULATOR})
        set_tests_properties(python_${name} PROPERTIES ENVIRONMENT PYTHONDONTWRITEBYTECODE=1 TIMEOUT 1200)
    endforeach()
endif()
