# Wingtip core (WP3).
#
# Host (Linux, gcc or clang): portable core, unit tests, wt_sim.
#   cmake -S . -B build/host && cmake --build build/host && ctest --test-dir build/host
# QNX 8.0 x86_64 (qcc 12.2): the same core plus the QNX processes.
#   source ~/qnx800/qnxsdp-env.sh
#   cmake -S . -B build/qnx -DCMAKE_TOOLCHAIN_FILE=src/cmake/qnx-x86_64.cmake && cmake --build build/qnx
cmake_minimum_required(VERSION 3.16)
project(wingtip C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(WT_WERROR "Treat warnings as errors" ON)
set(WT_WARN -Wall -Wextra -Wshadow -Wformat=2 -Wstrict-prototypes -Wmissing-prototypes)
if(WT_WERROR)
  list(APPEND WT_WARN -Werror)
endif()

add_library(wt_core STATIC
  src/core/wt_modes.c
  src/core/wt_cpr.c
  src/core/wt_track.c
  src/core/wt_tcas.c
  src/core/wt_log.c)
target_include_directories(wt_core PUBLIC src/core)
target_compile_options(wt_core PRIVATE ${WT_WARN})
target_link_libraries(wt_core PUBLIC m)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "QNX")
  add_executable(wt_sim src/host/wt_sim.c)
  target_compile_options(wt_sim PRIVATE ${WT_WARN})
  target_link_libraries(wt_sim wt_core)

  enable_testing()
  foreach(t modes cpr track tcas lowalt pipeline)
    add_executable(test_${t} tests/test_${t}.c)
    target_compile_options(test_${t} PRIVATE ${WT_WARN})
    target_link_libraries(test_${t} wt_core)
    add_test(NAME ${t} COMMAND test_${t})
  endforeach()
else()
  # QNX processes: message passing, resource managers, timers, secpol, trace.
  add_library(wt_qnx STATIC src/qnx/wt_rt.c)
  target_include_directories(wt_qnx PUBLIC src/qnx)
  target_compile_options(wt_qnx PRIVATE ${WT_WARN})
  # libham linked statically: the binaries then also run on images without libham.so.2.
  target_link_libraries(wt_qnx PUBLIC wt_core secpol $ENV{QNX_TARGET}/x86_64/usr/lib/libham.a)
  foreach(p rf1090 decode track alert annunciator wt_play wt_stat wt_probe)
    add_executable(${p} src/qnx/${p}.c)
    target_compile_options(${p} PRIVATE ${WT_WARN})
    target_link_libraries(${p} wt_qnx)
  endforeach()
  install(TARGETS rf1090 decode track alert annunciator wt_play wt_stat wt_probe DESTINATION bin)
endif()
