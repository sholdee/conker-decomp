# The tests of the start program of the Windows single .exe, under Wine (port/docs/packaging.md, "The single .exe"):
#
#     port/toolchain/windows/run.sh cmake -S port/package/starter -B port/build/starter -G Ninja
#     flock port/build/wine.lock port/toolchain/windows/run.sh ctest --test-dir port/build/starter --output-on-failure
#
# Each test builds small start programs with port/package/single_exe.py and llvm-mingw, and runs them under Wine.
cmake_minimum_required(VERSION 3.20)
project(sloprano64_starter LANGUAGES NONE)
enable_testing()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
foreach(case unpack damaged file_digest list existing race versions console old error icon)
  add_test(NAME starter_${case}
           COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/test_starter.py ${case}
                   ${CMAKE_CURRENT_BINARY_DIR}/work)
  set_tests_properties(starter_${case} PROPERTIES TIMEOUT 600)
endforeach()
