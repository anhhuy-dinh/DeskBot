# Host (macOS/Linux) tests for the DeskBot pure-logic pet core.
#   cmake -S test/pet_host -B build/pet_host && cmake --build build/pet_host && ./build/pet_host/pet_tests
cmake_minimum_required(VERSION 3.16)
project(pet_host_tests CXX)
set(CMAKE_CXX_STANDARD 20)
file(GLOB CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../main/pet/core/*.cc)
add_executable(pet_tests pet_tests.cc ${CORE})
target_include_directories(pet_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../main/pet/core)
target_compile_options(pet_tests PRIVATE -Wall -Wextra)
