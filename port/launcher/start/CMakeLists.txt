# The start role (include/launcher/start.h): port/package/start.py in C++. It uses the settings file and the ROM
# dialog of port/front (front_settings and front_rom), compiled here from their sources, because port/front's own
# project needs SDL and Dear ImGui.
set(front ${CMAKE_CURRENT_SOURCE_DIR}/../../front)
add_library(start_front STATIC ${front}/options.cpp ${front}/settings.cpp ${front}/rom_dialog.cpp)
target_include_directories(start_front PUBLIC ${front})
if(WIN32)
    target_link_libraries(start_front PUBLIC comdlg32 ole32 shell32)
else()
    target_link_libraries(start_front PUBLIC ${CMAKE_DL_LIBS})
endif()

add_library(launcher_start STATIC src/start.cpp src/pystr.cpp)
target_include_directories(launcher_start PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/../save)
target_link_libraries(launcher_start PUBLIC launcher_core start_front)

# Fixed answers of Python for the texts (repr, the codecs, lower, strip) and the log's line handling.
add_executable(start_test tests/start_test.cpp)
target_include_directories(start_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(start_test PRIVATE launcher_start)
add_test(NAME start COMMAND start_test)

# The comparison with start.py: start_probe is the native side, start_presenter the presenter that start.py asks.
add_executable(start_probe tests/start_probe.cpp)
target_include_directories(start_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(start_probe PRIVATE launcher_start)
add_executable(start_presenter tests/start_presenter.cpp)
target_link_libraries(start_presenter PRIVATE start_front)
if(WIN32)
    set_tests_properties(start PROPERTIES TIMEOUT 120)
endif()
# compare_start.py needs Python on the build machine. Under Wine (a cross build) it also needs the embeddable Windows
# Python named by PORT_WIN_PYTHON; without it the test is skipped. START_TEST_ROM may name a hard link of
# the player's ROM for the cases with the real SHA-1. Each variable of this test starts with START_TEST_.
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(start_wine)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        set(PORT_WIN_PYTHON "" CACHE FILEPATH "Windows python.exe (the embeddable Python of the package) for start_compare")
        set(start_wine --wine)
        if(PORT_WIN_PYTHON)
            list(APPEND start_wine --python ${PORT_WIN_PYTHON})
        endif()
    endif()
    add_test(NAME start_compare
             COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_start.py
                     --probe $<TARGET_FILE:start_probe> --presenter $<TARGET_FILE:start_presenter>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/compare ${start_wine})
    set_tests_properties(start_compare PROPERTIES TIMEOUT 1800 SKIP_RETURN_CODE 77
                         ENVIRONMENT PYTHONDONTWRITEBYTECODE=1)

    # The message windows of a failed start with the real play role (play/CMakeLists.txt makes the programs).
    set(start_program $<IF:$<TARGET_EXISTS:sloprano64>,sloprano64,sloprano64-nosdl>)
    set(start_message_wine)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        set(start_message_wine --wine)
    endif()
    add_test(NAME start_message
             COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/message_start.py
                     --launcher $<TARGET_FILE:${start_program}> --game $<TARGET_FILE:fakegame>
                     --presenter $<TARGET_FILE:fakepresenter> --work ${CMAKE_CURRENT_BINARY_DIR}/message
                     ${start_message_wine})
    set_tests_properties(start_message PROPERTIES TIMEOUT 600 ENVIRONMENT PYTHONDONTWRITEBYTECODE=1)
endif()
