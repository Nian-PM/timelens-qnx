cmake_minimum_required(VERSION 3.16)
project(timelens VERSION 0.1.0 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(timelens SHARED src/timelens.c)
target_include_directories(timelens PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(timelens PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(timelens PUBLIC m)

add_executable(test_core tests/test_core.c)
target_link_libraries(test_core PRIVATE timelens)
enable_testing()
add_test(NAME core_contracts COMMAND test_core)

# Native QNX sources are deliberately built by qnx/Makefile. Host compilation
# does not masquerade as QNX validation. See qnx/README.md for the target gate.
