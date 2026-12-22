cmake_minimum_required(VERSION 3.22)
project(FoundationSshVerifiedChecks LANGUAGES CXX)
enable_testing()

if(NOT FOUNDATION_BIN_DIR)
    message(FATAL_ERROR "Supply the matching Foundation runtime via FOUNDATION_BIN_DIR")
endif()
include("../../FoundationSDK.cmake")
add_executable(SshVerifiedChecks Checks.cpp)
target_link_libraries(SshVerifiedChecks PRIVATE Foundation::Foundation)
add_test(NAME SshVerified.Options COMMAND SshVerifiedChecks)

option(SSH_TEST_LOOPBACK "Run the isolated Python/AsyncSSH loopback fixture" OFF)
if(SSH_TEST_LOOPBACK)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME SshVerified.Loopback COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/Loopback.py" "$<TARGET_FILE:SshVerifiedChecks>")
endif()
get_property(checks DIRECTORY PROPERTY TESTS)
set_tests_properties(${checks} PROPERTIES TIMEOUT 60)
if(WIN32)
    set_tests_properties(${checks} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Foundation::Foundation>")
endif()
