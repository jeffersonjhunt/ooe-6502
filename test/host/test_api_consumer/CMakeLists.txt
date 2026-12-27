# A consumer of ooe-6502's test API from outside its tree (test_test_api.py): it finds the build tree's package
# and links ooe::test_api, nothing else, as a project of its own would.
#
#   cmake -S . -B out -Dooe-6502_DIR=<ooe-6502's build tree> && cmake --build out && out/boot_kit <kit>

cmake_minimum_required(VERSION 3.18)
project(ooe_test_api_consumer CXX)
set(CMAKE_CXX_STANDARD 17) # as oodos's and oobasic's tests: the test API's headers stay C++17 (issue 123)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ooe-6502 REQUIRED COMPONENTS test_api)
add_executable(boot_kit boot_kit.cpp)
target_link_libraries(boot_kit PRIVATE ooe::test_api)
