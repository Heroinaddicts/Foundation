cmake_minimum_required(VERSION 3.22)
project(FoundationSftpTemporaryChecks LANGUAGES CXX)
enable_testing()
if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "The offline SFTP fixture currently requires Windows and MSVC.")
endif()

set(SDK_ROOT "" CACHE PATH "Installed vcpkg triplet containing libssh2 headers and OpenSSL")
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(ssh "${root}/Components/Ssh")
add_executable(SftpPathPolicyChecks ../SftpPathPolicyChecks.cpp)
add_executable(SftpTemporaryChecks
    Checks.cpp
    "${ssh}/SftpSession.cpp"
    "${ssh}/SftpDirectory.cpp"
    "${ssh}/SftpPublish.cpp"
    "${ssh}/SftpTemporary.cpp"
    "${ssh}/SshTcpTunnel.cpp"
)
foreach(check IN ITEMS SftpPathPolicyChecks SftpTemporaryChecks)
    target_compile_features(${check} PRIVATE cxx_std_20)
    target_include_directories(${check} PRIVATE "${root}/FoundationApi")
    target_compile_options(${check} PRIVATE /utf-8 /EHsc)
    add_test(NAME ${check} COMMAND ${check})
    set_tests_properties(${check} PROPERTIES TIMEOUT 30)
endforeach()
target_include_directories(SftpTemporaryChecks PRIVATE
    "${ssh}" "${root}/Components" "${root}/Components/Interface" "${root}/Utils" "${SDK_ROOT}/include")
target_compile_definitions(SftpTemporaryChecks PRIVATE WIN32 NOMINMAX)
target_compile_options(SftpTemporaryChecks PRIVATE "/FI${CMAKE_CURRENT_LIST_DIR}/MockLibssh.h")
target_link_libraries(SftpTemporaryChecks PRIVATE "${SDK_ROOT}/lib/libcrypto.lib" ws2_32)
set_tests_properties(SftpTemporaryChecks PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${SDK_ROOT}/bin")
