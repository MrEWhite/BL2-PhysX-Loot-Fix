cmake_minimum_required(VERSION 3.15)
project(BL2-PhysX-Loot-Fix LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4 OR MSVC)
  message(FATAL_ERROR "Build with 32-bit MinGW-w64 (see README): the games are 32-bit, and the hook is written for GCC")
endif()

enable_language(RC)

add_library(BL2-PhysX-Loot-Fix SHARED
  src/dllmain.cpp
  src/loot_fix.cpp
  src/log.cpp
  src/version.rc)
set_target_properties(BL2-PhysX-Loot-Fix PROPERTIES PREFIX "" SUFFIX ".asi")
target_compile_definitions(BL2-PhysX-Loot-Fix PRIVATE NOMINMAX)
# -mstackrealign: the hook is entered from the game's code, which does not keep the stack aligned.
target_compile_options(BL2-PhysX-Loot-Fix PRIVATE -O2 -Wall -Wextra -fno-exceptions -fno-rtti -march=i686 -msse2 -mstackrealign)
# --no-insert-timestamp: identical source gives an identical file, so builds can be compared.
target_link_options(BL2-PhysX-Loot-Fix PRIVATE -static -static-libgcc -static-libstdc++ -s -Wl,--no-insert-timestamp)

# Runs the mod against the games' own code (tests/run.sh).
add_executable(loot_fix_test EXCLUDE_FROM_ALL tests/host.cpp)
target_compile_options(loot_fix_test PRIVATE -O1 -fno-exceptions)
target_link_options(loot_fix_test PRIVATE -static -Wl,--image-base,0x60000000)
