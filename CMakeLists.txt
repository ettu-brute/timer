cmake_minimum_required(VERSION 3.16)
project(timer CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/utf-8 /Zc:char8_t-)
else()
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8 -fpermissive -fno-char8_t)
endif()

# The library itself is header-only — nothing to build
add_library(timer_headers INTERFACE)
target_include_directories(timer_headers INTERFACE ${CMAKE_SOURCE_DIR}/include)

if(WIN32)
    target_link_libraries(timer_headers INTERFACE winmm)
elseif(APPLE)
    # mach_wait_until is in the system framework, no extra link needed
elseif(UNIX)
    target_link_libraries(timer_headers INTERFACE pthread rt)
endif()

# ── Tests time diffs ────────────────────────────────────────────────────────
add_executable(test_diffs tests/test_diff.cpp)

# ── Examples ────────────────────────────────────────────────────────────────

add_executable(basic_usage examples/basic_usage.cpp include/timer.hpp)
target_link_libraries(basic_usage PRIVATE timer_headers)

# ── Tests ───────────────────────────────────────────────────────────────────

enable_testing()

foreach(test_name test_basic test_cancel test_periodic test_reset test_precision)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE timer_headers)
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 30)
endforeach()
