# The player's save (port/tools/player_save.py), joined to launcher_core. The tests compare the native code with
# player_save.py and oschannel.py on the same inputs: compare_save.py and compare_paths.py run the Python code and
# save_tool on twin folders. On Windows save_tool runs under Wine, and the Python code is the Linux Python of the
# container.
find_package(Threads REQUIRED)
target_sources(launcher_core PRIVATE player_save.cpp files.cpp)
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(launcher_core PUBLIC Threads::Threads)

add_executable(save_tool tests/save_tool.cpp)
target_link_libraries(save_tool PRIVATE launcher_core)
if(WIN32)
    target_link_options(save_tool PRIVATE -municode)
endif()

# The comparisons need Python on the build machine. BUILD_TESTING=OFF (port/launcher/CMakeLists.txt) builds the
# library and save_tool without them.
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(save_wine)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        set(save_wine --wine)
    endif()
    set(port_tools ${CMAKE_CURRENT_SOURCE_DIR}/../../tools)
    add_test(NAME save_compare
             COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_save.py
                     --tool $<TARGET_FILE:save_tool> --tools ${port_tools} --work ${CMAKE_CURRENT_BINARY_DIR} ${save_wine})
    add_test(NAME paths_compare
             COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_paths.py
                     --tool $<TARGET_FILE:save_tool> --tools ${port_tools} ${save_wine})
    set_tests_properties(save_compare paths_compare PROPERTIES TIMEOUT 600)
endif()
