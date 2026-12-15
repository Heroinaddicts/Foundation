cmake_minimum_required(VERSION 3.22)
project(FoundationSftpDebugChecks LANGUAGES CXX)
enable_testing()
if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "The debug host fixture currently requires Windows and MSVC.")
endif()

set(SDK_ROOT "" CACHE PATH "Installed vcpkg triplet containing libssh2 headers and OpenSSL")
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(ssh "${root}/Components/Ssh")
add_executable(SshDebugPolicyChecks ../SshDebugPolicyChecks.cpp)
add_executable(SftpDebugChecks
    Checks.cpp
    "${ssh}/SftpSession.cpp"
    "${ssh}/SftpDirectory.cpp"
    "${ssh}/SftpPublish.cpp"
    "${ssh}/SftpDebug.cpp"
    "${ssh}/SshTcpTunnel.cpp"
)
foreach(check IN ITEMS SshDebugPolicyChecks SftpDebugChecks)
    target_compile_features(${check} PRIVATE cxx_std_20)
    target_include_directories(${check} PRIVATE "${root}/FoundationApi")
    target_compile_options(${check} PRIVATE /utf-8 /EHsc)
    add_test(NAME ${check} COMMAND ${check})
    set_tests_properties(${check} PROPERTIES TIMEOUT 30)
endforeach()
target_include_directories(SftpDebugChecks PRIVATE
    "${ssh}" "${root}/Components" "${root}/Components/Interface" "${root}/Utils" "${SDK_ROOT}/include")
target_compile_definitions(SftpDebugChecks PRIVATE WIN32 NOMINMAX)
target_compile_options(SftpDebugChecks PRIVATE "/FI${CMAKE_CURRENT_LIST_DIR}/MockLibssh.h")
target_link_libraries(SftpDebugChecks PRIVATE "${SDK_ROOT}/lib/libcrypto.lib" ws2_32)
set_tests_properties(SftpDebugChecks PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${SDK_ROOT}/bin")
