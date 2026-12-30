cmake_minimum_required(VERSION 3.21)
project(FoundationVcpkgTargetChecks NONE)
enable_testing()

function(check_target name expected)
    add_test(NAME VcpkgTarget.${name} COMMAND "${CMAKE_COMMAND}"
        "-DEXPECTED=${expected}" ${ARGN} -P "${CMAKE_CURRENT_SOURCE_DIR}/Target.cmake")
endfunction()

check_target(VS arm64-windows -DCMAKE_VS_PLATFORM_NAME=ARM64 -DCMAKE_GENERATOR_PLATFORM=x64)
check_target(VSVersion arm64-windows -DCMAKE_GENERATOR_PLATFORM=ARM64,version=10.0.26100.0)
check_target(VSDefault x86-windows -DCMAKE_VS_PLATFORM_NAME=Win32 -DCMAKE_GENERATOR_PLATFORM=version=10.0.26100.0)
check_target(NinjaCXX arm64-windows -DCMAKE_CXX_COMPILER_ARCHITECTURE_ID=ARM64 -DCMAKE_C_COMPILER_ARCHITECTURE_ID=X86)
check_target(NinjaC x86-windows -DCMAKE_C_COMPILER_ARCHITECTURE_ID=X86)
check_target(CXXTriple arm64-linux -DCMAKE_CXX_COMPILER_TARGET=aarch64-unknown-linux-gnu)
check_target(CTriple arm-linux -DCMAKE_C_COMPILER_TARGET=armv7-linux-gnueabihf)
check_target(Apple arm64-osx -DCMAKE_OSX_ARCHITECTURES=arm64)
check_target(Fallback x64-windows)
check_target(HostFallback arm64-linux -DCMAKE_SYSTEM_PROCESSOR= -DCMAKE_HOST_SYSTEM_PROCESSOR=aarch64)
check_target(Explicit custom-triplet -DVCPKG_TARGET_TRIPLET=custom-triplet -DCMAKE_GENERATOR_PLATFORM=unmapped)

# Run the real package resolver twice against the same cache.
foreach(arch IN ITEMS x64 arm64)
    add_test(NAME VcpkgTarget.Prefix.${arch} COMMAND "${CMAKE_COMMAND}"
        -S "${CMAKE_CURRENT_SOURCE_DIR}/Prefix" -B "${CMAKE_CURRENT_BINARY_DIR}/prefix"
        -G "${CMAKE_GENERATOR}" "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DVCPKG_TARGET_TRIPLET=${arch}-linux")
endforeach()
set_tests_properties(VcpkgTarget.Prefix.x64 PROPERTIES FIXTURES_SETUP FirstPrefix)
set_tests_properties(VcpkgTarget.Prefix.arm64 PROPERTIES FIXTURES_REQUIRED FirstPrefix)
