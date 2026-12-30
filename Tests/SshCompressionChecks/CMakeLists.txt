cmake_minimum_required(VERSION 3.22)
project(FoundationSshCompressionChecks LANGUAGES CXX)
enable_testing()

set(SDK_ROOT "" CACHE PATH "Installed libssh2 triplet")
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(ssh "${root}/Components/Ssh")
find_library(sshLibrary NAMES ssh2 libssh2 PATHS "${SDK_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
add_executable(SshCompressionChecks Checks.cpp "${ssh}/SshRoute.cpp")
target_compile_features(SshCompressionChecks PRIVATE cxx_std_20)
target_include_directories(SshCompressionChecks PRIVATE
    "${root}/FoundationApi" "${ssh}" "${root}/Components" "${root}/Components/Interface"
    "${root}/Utils" "${SDK_ROOT}/include")
target_link_libraries(SshCompressionChecks PRIVATE "${sshLibrary}")
if(MSVC)
    target_compile_definitions(SshCompressionChecks PRIVATE WIN32 NOMINMAX)
    target_compile_options(SshCompressionChecks PRIVATE /utf-8 /EHsc "/FI${CMAKE_CURRENT_LIST_DIR}/Probe.h")
    target_link_libraries(SshCompressionChecks PRIVATE ws2_32)
else()
    target_compile_options(SshCompressionChecks PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/Probe.h")
endif()
add_test(NAME SshCompression.Offer COMMAND SshCompressionChecks)
set_tests_properties(SshCompression.Offer PROPERTIES TIMEOUT 15
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${SDK_ROOT}/bin")
