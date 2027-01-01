cmake_minimum_required(VERSION 3.22)
project(FoundationSystemFileWatcherChecks LANGUAGES CXX)
enable_testing()
if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "These atomic replacement checks require Windows and MSVC.")
endif()

set(SDK_ROOT "" CACHE PATH "Installed triplet containing libuv")
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_executable(SystemFileWatcherChecks Checks.cpp
    "${root}/Components/System/SystemFileWatchers.cpp")
target_compile_features(SystemFileWatcherChecks PRIVATE cxx_std_20)
target_compile_options(SystemFileWatcherChecks PRIVATE /W4 /permissive- /utf-8 /EHsc /Zc:preprocessor)
target_compile_definitions(SystemFileWatcherChecks PRIVATE
    WIN32 NOMINMAX WIN32_LEAN_AND_MEAN FOUNDATION_UTILS_SAFE_SYSTEM_BUILD)
target_include_directories(SystemFileWatcherChecks PRIVATE "${root}/Components/System"
    "${root}/FoundationApi" "${root}/Utils" "${SDK_ROOT}/include")
target_link_libraries(SystemFileWatcherChecks PRIVATE "${SDK_ROOT}/lib/uv.lib")
add_test(NAME SystemFileWatcherChecks COMMAND SystemFileWatcherChecks)
set_tests_properties(SystemFileWatcherChecks PROPERTIES TIMEOUT 90
    FAIL_REGULAR_EXPRESSION "\\[Foundation\\]\\[System\\]"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${SDK_ROOT}/bin")
