# The play role of the native launcher (include/launcher/play.h): port/tools/play in package mode. Its logic joins
# launcher_core and has no SDL. It reads the settings file with the presenter's own code (port/front settings.cpp and
# options.cpp), compiled here because port/front/CMakeLists.txt needs SDL and Dear ImGui.
add_library(front_settings_lite STATIC ../../front/options.cpp ../../front/settings.cpp)
target_include_directories(front_settings_lite PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../front)

target_sources(launcher_core PRIVATE
    graphics_choice.cpp launch.cpp menu.cpp movie_loop.cpp options.cpp play.cpp play_texts.cpp renderer_choice.cpp
    script.cpp session_folders.cpp session_report.cpp stalls.cpp)
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(launcher_core PUBLIC front_settings_lite)

# The program. With a static SDL 2 (port/launcher/sdl/build.sh) it is the launcher that a package ships: sloprano64.
# Without SDL (port/ci.sh) the same program has no controller and no sound, for the tests: sloprano64-nosdl. Both have
# the start role (port/launcher/start) as their default role and the play role behind --play-role (main.cpp).
find_package(SDL2 CONFIG QUIET)
if(TARGET SDL2::SDL2-static AND TARGET launcher_sdl_input AND TARGET launcher_sdl_audio)
    add_executable(sloprano64 main.cpp)
    target_compile_definitions(sloprano64 PRIVATE LAUNCHER_SDL)
    target_link_libraries(sloprano64 PRIVATE launcher_sdl_input launcher_sdl_audio launcher_start)
    set(play_program sloprano64)
    set(play_sdl --sdl)  # the cases with sound: Python's sound helper loads the SDL of the system
    # The journal with SDL's own SIGTERM handler in place (tests/journal_sdl_test.cpp).
    add_executable(journal_sdl_test tests/journal_sdl_test.cpp)
    target_link_libraries(journal_sdl_test PRIVATE launcher_sdl_input)
    add_test(NAME journal_sdl COMMAND journal_sdl_test WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(journal_sdl PROPERTIES TIMEOUT 300 ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
else()
    add_executable(sloprano64-nosdl main.cpp)
    target_link_libraries(sloprano64-nosdl PRIVATE launcher_core launcher_start)
    set(play_program sloprano64-nosdl)
    set(play_sdl)
endif()
if(WIN32)
    target_link_libraries(${play_program} PRIVATE shell32)  # CommandLineToArgvW
    # The program icon (port/front/window_icon.h): resource ICON 1, for Explorer, the taskbar and the message windows.
    include(${CMAKE_CURRENT_SOURCE_DIR}/../../front/window_icon.cmake)
    sloprano64_icon_resource(icon_resource)
    target_sources(${play_program} PRIVATE ${icon_resource})
endif()

# The fake children of the tests: the game (both programs, by the variables CONKER_PLAY and CONKER_NATIVE) and the
# presenter. The game's name must not start with conker, c32 or c64 (game_count in port/tools/rt64gate.py counts those).
add_executable(fakegame tests/fake_game.cpp)
target_link_libraries(fakegame PRIVATE launcher_core)
if(UNIX AND NOT APPLE)
    # Not PIE: glibc's backtrace_symbols_fd then writes frames as PROGRAM[0xADDRESS], which the crash report must keep.
    target_compile_options(fakegame PRIVATE -fno-pie)
    target_link_options(fakegame PRIVATE -no-pie)
endif()
add_executable(fakepresenter tests/fake_presenter.cpp)
target_link_libraries(fakepresenter PRIVATE launcher_core)

add_executable(play_unit tests/play_unit.cpp)
target_link_libraries(play_unit PRIVATE launcher_core)
add_test(NAME play_unit COMMAND play_unit)

# The comparison with Python play: the same cases through a package copy of play and through the native program,
# with the fake children, then every file, text and child command is compared.
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    # Windows: the embeddable Windows Python under Wine runs the comparison, and so Python play too.
    set(PORT_WIN_PYTHON "" CACHE FILEPATH "python.exe of the embeddable Windows Python, for play_compare under Wine")
    set(play_python ${Python3_EXECUTABLE})
    set(play_wine)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        if(PORT_WIN_PYTHON)
            set(play_python wine ${PORT_WIN_PYTHON})
        else()
            set(play_wine --wine)
        endif()
    endif()
    # The long tests run in parts beside each other, each in its own folder. tests/parts.py gives each case to exactly
    # one part. COST: ctest starts the long ones first.
    set(play_compare_parts 4)
    foreach(part RANGE 1 ${play_compare_parts})
        add_test(NAME play_compare_${part}
                 COMMAND ${play_python} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/compare-${part} --part ${part}/${play_compare_parts}
                         ${play_wine} ${play_sdl})
        set_tests_properties(play_compare_${part} PROPERTIES TIMEOUT 1800 SKIP_RETURN_CODE 77 COST 60
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endforeach()

    # The journal on a slow disk (the script's journal-delay), with the packages of play_compare: the game does not
    # wait for the journal's writes, the queue is bounded, and a killed launcher keeps the promised rows.
    foreach(part 1/2 2/2 short)
        string(REGEX REPLACE "/.*" "" name ${part})
        add_test(NAME journal_queue_${name}
                 COMMAND ${play_python} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/journal_queue.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/journal-queue-${name} --part ${part} ${play_wine})
        set_tests_properties(journal_queue_${name} PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77 COST 60
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endforeach()
    # Alone: it measures how long the fake game waits.
    set_tests_properties(journal_queue_short PROPERTIES RUN_SERIAL TRUE)

    # SIGINT, SIGTERM and SIGHUP (Windows: the close of the console and a logoff) at each step of the start and the end
    # of play (the script's signal-at): the journal and the player's save stay complete.
    set(play_window)
    if(WIN32 AND PORT_WIN_PYTHON)
        set(play_window ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/wine_window.py
                        ${CMAKE_CURRENT_BINARY_DIR}/session-signals-wine)
    endif()
    add_test(NAME session_signals
             COMMAND ${play_window} ${play_python} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/session_signals.py
                     --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                     --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                     --work ${CMAKE_CURRENT_BINARY_DIR}/session-signals ${play_wine})
    set_tests_properties(session_signals PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77 COST 90
                         ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")

    # The start role and the play role of the same program together, as the package starts them
    # (tests/start_play.py). It needs no Python play, only Python on the build machine. Under Wine the test builds the
    # starter's runner.exe (port/package/starter/test/runner.c), which gives each start the test's LOCALAPPDATA and
    # APPDATA.
    set(start_play_wine)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        set(start_play_wine --wine)
    endif()
    # Linux: a full disk for the start log at a chosen line (tests/log_full_shim.cpp, by LD_PRELOAD).
    set(start_play_shim)
    if(UNIX AND NOT APPLE)
        add_library(logfullshim MODULE tests/log_full_shim.cpp)
        target_link_libraries(logfullshim PRIVATE ${CMAKE_DL_LIBS})
        set(start_play_shim --shim $<TARGET_FILE:logfullshim>)
    endif()
    add_test(NAME start_play
             COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/start_play.py
                     --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                     --presenter $<TARGET_FILE:fakepresenter> --work ${CMAKE_CURRENT_BINARY_DIR}/start-play
                     ${start_play_wine} ${start_play_shim})
    set_tests_properties(start_play PROPERTIES TIMEOUT 1200 SKIP_RETURN_CODE 77 COST 40
                         ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")

    # A full disk during play, for the recording, the player's save or both (tests/disk_full_shim.cpp, by LD_PRELOAD).
    # Linux only here: the Windows tree has no compiler for the shim (disk_full.py --wine takes the one of a Linux tree).
    if(UNIX AND NOT APPLE)
        add_library(diskfullshim MODULE tests/disk_full_shim.cpp)
        target_link_libraries(diskfullshim PRIVATE ${CMAKE_DL_LIBS})
        set(disk_full_parts 5)
        foreach(part RANGE 1 ${disk_full_parts})
            add_test(NAME disk_full_${part}
                     COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/disk_full.py
                             --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                             --presenter $<TARGET_FILE:fakepresenter>
                             --work ${CMAKE_CURRENT_BINARY_DIR}/disk-full-${part}
                             --shim $<TARGET_FILE:diskfullshim> --part ${part}/${disk_full_parts})
            set_tests_properties(disk_full_${part} PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 COST 70
                                 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        endforeach()
    endif()

    # The keyboard and mouse buttons of player 1 (launcher/keyboard.h): native only, with the fake game's
    # window messages. The test starts the launcher as a Linux program (bwrap, Linux paths), so the Windows trees
    # do not have it.
    if(NOT WIN32)
        add_test(NAME play_keyboard
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/keyboard_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/keyboard)
        set_tests_properties(play_keyboard PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()

    # The controls of ordinary play (launcher/controls.h): native only, Python play keeps the fixed map.
    # Linux only, as play_keyboard.
    if(NOT WIN32)
        add_test(NAME play_controls
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/controls_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/controls)
        set_tests_properties(play_controls PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()

    # Rumble Paks (launcher/pad.h Motors): native only, Python play has no rumble. Linux only, as
    # play_keyboard.
    if(NOT WIN32)
        add_test(NAME play_rumble
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/rumble_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/rumble)
        set_tests_properties(play_rumble PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # --best-model: native only, Python play does not have it. Linux only, as play_keyboard.
        add_test(NAME play_best_model
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/best_model_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/best-model)
        set_tests_properties(play_best_model PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # The look input of the modern controls (launcher/look.h), in play, in the recording and in its replay.
        add_test(NAME play_look
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/look_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/look)
        set_tests_properties(play_look PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # The camera inversion only where the game turns a camera: native only.
        add_test(NAME play_turns
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/turns_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/turns)
        set_tests_properties(play_turns PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # The ports of controllers in XInput slots, in play, in the recording and in its replay (launcher/pad.h PadPorts).
        add_test(NAME play_ports
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/ports_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/ports)
        set_tests_properties(play_ports PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # The file with the monitor of the last play goes to the game's window in ordinary play only.
        add_test(NAME play_monitor
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/monitor_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/monitor)
        set_tests_properties(play_monitor PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        # The conversion of .htc texture packs while the game runs.
        add_test(NAME play_packs
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/packs_play.py
                         --launcher $<TARGET_FILE:${play_program}> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/packs)
        set_tests_properties(play_packs PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()

    # Four controllers through SDL's virtual game controllers: only with the test SDL, which has
    # virtual joysticks (the virtual tree of port/launcher/sdl/build.sh).
    if(TARGET sloprano64 AND LAUNCHER_SDL_VIRTUAL_JOYSTICK)
        add_test(NAME play_virtual_ports
                 COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/virtual_ports.py
                         --launcher $<TARGET_FILE:sloprano64> --game $<TARGET_FILE:fakegame>
                         --presenter $<TARGET_FILE:fakepresenter> --repo ${CMAKE_CURRENT_SOURCE_DIR}/../../..
                         --work ${CMAKE_CURRENT_BINARY_DIR}/virtual-ports)
        set_tests_properties(play_virtual_ports PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77
                             ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()
endif()
