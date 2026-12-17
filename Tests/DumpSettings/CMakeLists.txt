cmake_minimum_required(VERSION 3.21)
project(FoundationDumpSettingsChecks LANGUAGES CXX)
enable_testing()
include("../../UtilsApi.cmake")
add_executable(DumpSettingsChecks Checks.cpp)
target_link_libraries(DumpSettingsChecks PRIVATE Foundation::UtilsApi)
foreach(mode IN ITEMS default explicit)
    set(work "${CMAKE_CURRENT_BINARY_DIR}/run-${mode}")
    file(MAKE_DIRECTORY "${work}")
    add_test(NAME DumpSettings.${mode} COMMAND DumpSettingsChecks ${mode})
    set_tests_properties(DumpSettings.${mode} PROPERTIES
        WORKING_DIRECTORY "${work}"
        ENVIRONMENT "FOUNDATION_CRASH_ARTIFACT_DIR=ignored;FOUNDATION_RUN_ID=unexpected;FOUNDATION_GENERATION=unexpected")
endforeach()
