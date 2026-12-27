# Processes and channels of the native launcher (include/launcher/proc.h). port/launcher/CMakeLists.txt adds this
# folder after launcher_core; its sources join launcher_core, and its tests start small fake children (proc_fake).
if(WIN32)
    target_sources(launcher_core PRIVATE src/common.cpp src/win32.cpp)
else()
    target_sources(launcher_core PRIVATE src/common.cpp src/posix.cpp)
endif()
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# The fake child of the tests. Its name must not start with conker, c32 or c64: the test tools count a process with
# such a name as a running game (game_count in port/tools/rt64gate.py).
add_executable(proc_fake tests/proc_fake.cpp)
target_link_libraries(proc_fake PRIVATE launcher_core)
if(WIN32)
    target_link_libraries(proc_fake PRIVATE shell32)  # CommandLineToArgvW
endif()
add_executable(proc_test tests/proc_test.cpp)
target_link_libraries(proc_test PRIVATE launcher_core)
# The smoke run with the real programs (tests/proc_smoke.cpp). It needs the ROM and the built game, so it is no ctest.
add_executable(proc_smoke tests/proc_smoke.cpp)
target_link_libraries(proc_smoke PRIVATE launcher_core)
add_test(NAME proc COMMAND proc_test $<TARGET_FILE:proc_fake>)
if(WIN32)
    # Wine starts slowly on a busy machine, and each case starts several Windows processes. The crash cases need
    # Wine's debugger off, as in port/toolchain/windows/wine-tests.sh: otherwise winedbg takes the crash, and the
    # status is not the exception code that Windows gives. Windows itself ignores the variable.
    set_tests_properties(proc PROPERTIES TIMEOUT 600 ENVIRONMENT "WINEDLLOVERRIDES=winedbg.exe=d")
else()
    set_tests_properties(proc PROPERTIES TIMEOUT 180)
endif()
