# Texture packs of N64 emulators (.htc), converted into packs for RT64, joined to launcher_core.
find_package(Threads REQUIRED)
set(names ${CMAKE_CURRENT_SOURCE_DIR}/../../textures/names.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${names})
file(READ ${names} TEXTURE_NAMES)
configure_file(src/names.cpp.in names.cpp @ONLY)
target_sources(launcher_core PRIVATE src/converter.cpp src/htc.cpp src/work.cpp src/picture.cpp src/bc7.cpp src/gzip_reader.cpp src/inflate_stream.cpp
               ${CMAKE_CURRENT_BINARY_DIR}/names.cpp)
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(launcher_core PUBLIC Threads::Threads)
# The compressor tries many colors for each block, so it is always built for speed.
set_source_files_properties(src/bc7.cpp TARGET_DIRECTORY launcher_core PROPERTIES COMPILE_OPTIONS -O3)

add_executable(htc_tool tests/htc_tool.cpp)
target_link_libraries(htc_tool PRIVATE launcher_core)
if(WIN32)
    target_link_options(htc_tool PRIVATE -municode)
endif()
# Python makes the packs of the test, good and bad ones.
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME htc_packs COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_htc.py
             ${CMAKE_CURRENT_BINARY_DIR}/htc-test ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:htc_tool>)
    set_tests_properties(htc_packs PROPERTIES TIMEOUT 600)
endif()
