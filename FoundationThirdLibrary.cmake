include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/CMake/FoundationBinDirectory.cmake")

get_filename_component(
    FOUNDATION_ROOT
    "${CMAKE_CURRENT_LIST_DIR}"
    ABSOLUTE
)

set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL Release)
set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)

option(
    FOUNDATION_AUTO_INSTALL_THIRD_PARTY
    "Download and install missing Foundation third-party dependencies."
    ON
)

function(FoundationResolveMsvcSystemRuntime)
    if(NOT MSVC OR NOT WIN32)
        set_property(
            GLOBAL
            PROPERTY FOUNDATION_MSVC_SYSTEM_RUNTIME_LIBS
            ""
        )
        return()
    endif()

    if(NOT MSVC_REDIST_DIR AND IS_DIRECTORY "$ENV{VCToolsRedistDir}")
        file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" MSVC_REDIST_DIR)
    endif()
    if(NOT MSVC_REDIST_DIR AND CMAKE_CXX_COMPILER MATCHES "^(.+)/Tools/MSVC/[^/]+/bin/")
        set(vcDirectory "${CMAKE_MATCH_1}")
        set(redistVersionFile "${vcDirectory}/Auxiliary/Build/Microsoft.VCRedistVersion.default.txt")
        if(EXISTS "${redistVersionFile}")
            file(STRINGS "${redistVersionFile}" redistVersion LIMIT_COUNT 1)
            if(redistVersion MATCHES "^[0-9]+(\\.[0-9]+)+$")
                set(MSVC_REDIST_DIR "${vcDirectory}/Redist/MSVC/${redistVersion}")
            endif()
        endif()
    endif()

    # Older CMake versions recognize newer compilers as v143. Use a complete
    # CRT from the selected installation and target architecture.
    set(redistLibraries "")
    string(TOLOWER "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" runtimeArchitecture)
    if(MSVC_VERSION GREATER_EQUAL 1930 AND MSVC_REDIST_DIR AND runtimeArchitecture)
        set(architectureRedist "${MSVC_REDIST_DIR}/${runtimeArchitecture}")
        if(NOT IS_DIRECTORY "${architectureRedist}/Microsoft.VC${MSVC_TOOLSET_VERSION}.CRT")
            file(GLOB crtDirectories LIST_DIRECTORIES true "${architectureRedist}/Microsoft.VC*.CRT")
            list(SORT crtDirectories COMPARE NATURAL ORDER DESCENDING)
            foreach(crtDirectory IN LISTS crtDirectories)
                if(EXISTS "${crtDirectory}/msvcp140.dll"
                    AND EXISTS "${crtDirectory}/vcruntime140.dll"
                    AND EXISTS "${crtDirectory}/concrt140.dll")
                    file(GLOB redistLibraries LIST_DIRECTORIES false "${crtDirectory}/*.dll")
                    message(STATUS "Foundation MSVC runtime: ${crtDirectory}")
                    break()
                endif()
            endforeach()
        endif()
    endif()

    if(redistLibraries)
        set(msvcSystemRuntimeLibraries ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} ${redistLibraries})
    else()
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
        include(InstallRequiredSystemLibraries)
        set(msvcSystemRuntimeLibraries ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
    endif()
    list(REMOVE_DUPLICATES msvcSystemRuntimeLibraries)

    foreach(runtimeLibrary IN LISTS msvcSystemRuntimeLibraries)
        if(NOT EXISTS "${runtimeLibrary}")
            message(FATAL_ERROR
                "Required MSVC runtime library does not exist: "
                "${runtimeLibrary}"
            )
        endif()
    endforeach()

    set_property(
        GLOBAL
        PROPERTY FOUNDATION_MSVC_SYSTEM_RUNTIME_LIBS
        "${msvcSystemRuntimeLibraries}"
    )
endfunction()

FoundationResolveMsvcSystemRuntime()

set(
    FOUNDATION_VCPKG_COMMIT
    "f87344cac03158cbf1467264565f1fd36b382a24"
    CACHE STRING
    "Pinned vcpkg commit used by the Foundation solution."
)
# Remember which paths were computed so a new Bin can move the defaults
# without replacing independently configured dependency locations.
function(_foundation_dependency_path name defaultPath legacyDefault description)
    set(marker "${name}_AUTOMATIC_PATH")
    set(previousDefault "${legacyDefault}")
    if(DEFINED CACHE{${marker}})
        set(previousDefault "$CACHE{${marker}}")
    endif()
    if(NOT DEFINED CACHE{${name}} OR "$CACHE{${name}}" STREQUAL "${previousDefault}")
        set(${name} "${defaultPath}" CACHE PATH "${description}" FORCE)
        set(${marker} "${defaultPath}" CACHE INTERNAL "Automatic path for ${name}.")
    else()
        set(${name} "$CACHE{${name}}" CACHE PATH "${description}")
        set(${marker} "" CACHE INTERNAL "Automatic path for ${name}.")
    endif()
endfunction()

FoundationGetBinDirectory(foundationBinDirectory)
# Old build trees cached these exact, unnormalized defaults.
set(legacyDepsDirectory "${FOUNDATION_ROOT}/../../Bin/Deps")
_foundation_dependency_path(FOUNDATION_DEPS_DIR
    "${foundationBinDirectory}/Deps" "${legacyDepsDirectory}"
    "Dependency root owned by the Foundation solution."
)
_foundation_dependency_path(FOUNDATION_VCPKG_ROOT
    "${FOUNDATION_DEPS_DIR}/vcpkg" "${legacyDepsDirectory}/vcpkg"
    "Pinned vcpkg checkout owned by Foundation."
)
_foundation_dependency_path(FOUNDATION_VCPKG_BINARY_CACHE
    "${FOUNDATION_DEPS_DIR}/vcpkg-binary-cache" "${legacyDepsDirectory}/vcpkg-binary-cache"
    "Binary cache used by Foundation vcpkg installs."
)
set(
    FOUNDATION_VCPKG_OVERLAY_TRIPLETS
    ""
    CACHE PATH
    "Optional directory containing Foundation-owned vcpkg target triplets."
)

function(FoundationDetectVcpkgArchitecture outArchitecture)
    # VS resolves its actual platform even when -A only specifies an SDK.
    # The raw generator platform may include ",version=..." qualifiers.
    set(platformArchitecture "${CMAKE_VS_PLATFORM_NAME}")
    if(NOT platformArchitecture)
        string(REGEX REPLACE ",.*$" "" platformArchitecture "${CMAKE_GENERATOR_PLATFORM}")
        if(platformArchitecture MATCHES "=")
            set(platformArchitecture "")
        endif()
    endif()
    if("${platformArchitecture}" STREQUAL "" AND APPLE AND DEFINED CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES architectureCount)
        if(architectureCount GREATER 1)
            message(FATAL_ERROR
                "Foundation vcpkg integration does not support a universal macOS build in one tree. "
                "Configure one build directory per CMAKE_OSX_ARCHITECTURES value."
            )
        elseif(architectureCount EQUAL 1)
            set(platformArchitecture "${CMAKE_OSX_ARCHITECTURES}")
        endif()
    endif()
    # Ninja with an MSVC cross environment can report the host processor
    # even when the compiler emits a different machine type.
    foreach(source IN ITEMS CMAKE_CXX_COMPILER_TARGET CMAKE_C_COMPILER_TARGET
                            CMAKE_CXX_COMPILER_ARCHITECTURE_ID CMAKE_C_COMPILER_ARCHITECTURE_ID
                            CMAKE_SYSTEM_PROCESSOR CMAKE_HOST_SYSTEM_PROCESSOR)
        if(NOT platformArchitecture AND ${source})
            set(platformArchitecture "${${source}}")
            if(source MATCHES "_COMPILER_TARGET$")
                string(REGEX REPLACE "-.*$" "" platformArchitecture "${platformArchitecture}")
            endif()
            break()
        endif()
    endforeach()

    string(TOLOWER "${platformArchitecture}" normalizedArchitecture)
    if(normalizedArchitecture MATCHES "^(x64|amd64|x86_64)$")
        set(vcpkgArchitecture "x64")
    elseif(normalizedArchitecture MATCHES "^(arm64|aarch64)$")
        set(vcpkgArchitecture "arm64")
    elseif(normalizedArchitecture MATCHES "^(win32|x86|i[3-6]86)$")
        set(vcpkgArchitecture "x86")
    elseif(normalizedArchitecture MATCHES "^(arm|armv7|armv7l)$")
        set(vcpkgArchitecture "arm")
    else()
        message(FATAL_ERROR
            "Foundation cannot map platform architecture '${platformArchitecture}' to a vcpkg triplet. "
            "Set VCPKG_TARGET_TRIPLET explicitly."
        )
    endif()

    set(${outArchitecture} "${vcpkgArchitecture}" PARENT_SCOPE)
endfunction()

if(NOT DEFINED VCPKG_TARGET_TRIPLET OR "${VCPKG_TARGET_TRIPLET}" STREQUAL "")
    FoundationDetectVcpkgArchitecture(vcpkgArchitecture)
    if(WIN32)
        set(detectedTriplet "${vcpkgArchitecture}-windows")
    elseif(APPLE)
        set(detectedTriplet "${vcpkgArchitecture}-osx")
    elseif(UNIX)
        set(detectedTriplet "${vcpkgArchitecture}-linux")
    else()
        message(FATAL_ERROR "Foundation cannot select a vcpkg triplet for this platform.")
    endif()
    set(VCPKG_TARGET_TRIPLET "${detectedTriplet}" CACHE STRING "Foundation vcpkg target triplet.")
endif()

set(
    FOUNDATION_VCPKG_INSTALLED_DIR
    "${FOUNDATION_VCPKG_ROOT}/installed"
    CACHE INTERNAL
    "Foundation vcpkg installed directory."
    FORCE
)

function(FoundationRunThirdPartyCommand description)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE commandResult
        OUTPUT_VARIABLE commandOutput
        ERROR_VARIABLE commandError
        ECHO_OUTPUT_VARIABLE
        ECHO_ERROR_VARIABLE
    )
    if(NOT "${commandResult}" STREQUAL "0")
        message(FATAL_ERROR
            "${description} failed with exit code ${commandResult}.\n"
            "${commandOutput}\n${commandError}"
        )
    endif()
endfunction()

function(_foundation_windows_host outHost)
    cmake_host_system_information(RESULT processor QUERY OS_PLATFORM)
    string(TOLOWER "${processor}" cpu)
    if(cpu MATCHES "^(amd64|x86_64|x64)$")
        set(cpu x64)
    elseif(cpu MATCHES "^(x86|i[3-6]86)$")
        set(cpu x86)
    endif()
    set(${outHost} "${cpu}" PARENT_SCOPE)
endfunction()

# A failed CreateProcess can report only "unknown error". Require positive
# evidence from the PE header before replacing a tool. Do not infer Windows
# emulation support from the target triplet or reject a runnable binary.
function(_foundation_foreign_windows_tool tool host outMachine)
    set(${outMachine} "" PARENT_SCOPE)
    if(NOT host MATCHES "^(x64|x86)$" OR IS_SYMLINK "${tool}" OR NOT EXISTS "${tool}")
        return()
    endif()
    file(SIZE "${tool}" size)
    if(size LESS 64)
        return()
    endif()
    file(READ "${tool}" magic LIMIT 2 HEX)
    file(READ "${tool}" pointer OFFSET 60 LIMIT 4 HEX)
    if(NOT magic STREQUAL "4d5a" OR NOT pointer MATCHES "^(..)(..)(..)(..)$")
        return()
    endif()
    math(EXPR offset "0x${CMAKE_MATCH_4}${CMAKE_MATCH_3}${CMAKE_MATCH_2}${CMAKE_MATCH_1}")
    math(EXPR end "${offset} + 24")
    if(offset LESS 64 OR end GREATER size)
        return()
    endif()
    file(READ "${tool}" header OFFSET ${offset} LIMIT 6 HEX)
    if(header STREQUAL "5045000064aa")
        set(${outMachine} "ARM64 (0xAA64)" PARENT_SCOPE)
    elseif(header STREQUAL "50450000c401")
        set(${outMachine} "ARM (0x01C4)" PARENT_SCOPE)
    elseif(host STREQUAL "x86" AND header STREQUAL "504500006486")
        set(${outMachine} "AMD64 (0x8664)" PARENT_SCOPE)
    endif()
endfunction()

function(_foundation_probe_vcpkg tool outResult outLog)
    execute_process(COMMAND "${tool}" version TIMEOUT 30
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
    set(${outResult} "${result}" PARENT_SCOPE)
    set(${outLog} "${log}" PARENT_SCOPE)
endfunction()

# Called under FoundationInstallThirdParty's checkout/install lock.
function(_foundation_ensure_windows_vcpkg tool)
    _foundation_windows_host(host)
    set(context "Foundation vcpkg '${tool}' on Windows host ${host}")
    set(backup "")
    if(EXISTS "${tool}" OR IS_SYMLINK "${tool}")
        _foundation_probe_vcpkg("${tool}" result log)
        if(result STREQUAL "0")
            return()
        endif()
        set(foreign "")
        if(NOT result MATCHES "^-?[0-9]+$|timeout" AND NOT IS_DIRECTORY "${tool}")
            _foundation_foreign_windows_tool("${tool}" "${host}" foreign)
        endif()
        if(NOT foreign)
            message(FATAL_ERROR "${context}: version failed (${result}). Existing tool kept.\n${log}")
        endif()
        message(STATUS "${context}: cannot launch ${foreign} (${result}), rebuilding from pinned checkout")
        string(RANDOM LENGTH 12 id)
        set(backup "${tool}.${id}.bak")
        file(RENAME "${tool}" "${backup}" RESULT saved NO_REPLACE)
        if(NOT saved STREQUAL "0")
            message(FATAL_ERROR "${context}: cannot preserve original tool: ${saved}")
        endif()
    endif()

    # Do not raise a fatal error until the original executable is restored.
    set(bootstrap "${FOUNDATION_VCPKG_ROOT}/bootstrap-vcpkg.bat")
    execute_process(COMMAND cmd /d /c call "${bootstrap}" -disableMetrics
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log
        ECHO_OUTPUT_VARIABLE ECHO_ERROR_VARIABLE)
    set(step "bootstrap '${bootstrap}'")
    if(result STREQUAL "0")
        set(step "version after bootstrap")
        _foundation_probe_vcpkg("${tool}" result log)
    endif()
    if(NOT result STREQUAL "0")
        set(reason "${context}: ${step} failed (${result}).\n${log}")
        if(backup)
            file(RENAME "${backup}" "${tool}" RESULT restored)
            if(NOT restored STREQUAL "0")
                message(FATAL_ERROR "${reason}\nRestore failed (${restored}). Original saved at '${backup}'.")
            endif()
        elseif(EXISTS "${tool}" AND NOT IS_DIRECTORY "${tool}")
            file(REMOVE "${tool}")
        endif()
        message(FATAL_ERROR "${reason}")
    endif()
    if(backup)
        file(REMOVE "${backup}")
    endif()
endfunction()

# A restored checkout can have a runnable vcpkg but foreign unpacked tools.
# Inspect only the executables at the top of each tool, never run them.
function(_foundation_windows_vcpkg_downloads outDirectory)
    set(${outDirectory} "${VCPKG_DOWNLOADS}" PARENT_SCOPE)
    if(DEFINED VCPKG_DOWNLOADS OR NOT IS_DIRECTORY "${FOUNDATION_VCPKG_ROOT}/downloads/tools")
        return()
    endif()
    _foundation_windows_host(host)
    file(GLOB tools LIST_DIRECTORIES false "${FOUNDATION_VCPKG_ROOT}/downloads/tools/*/*.exe")
    foreach(tool IN LISTS tools)
        _foundation_foreign_windows_tool("${tool}" "${host}" foreign)
        if(foreign)
            set(downloads "${FOUNDATION_VCPKG_ROOT}/downloads-host-${host}")
            file(MAKE_DIRECTORY "${downloads}")
            message(STATUS "Foundation vcpkg: ${foreign} tool '${tool}' on ${host} host. Using '${downloads}'.")
            set(${outDirectory} "${downloads}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

function(FoundationEnsureVcpkg outExecutable)
    if(NOT FOUNDATION_AUTO_INSTALL_THIRD_PARTY)
        message(FATAL_ERROR "FoundationEnsureVcpkg cannot run when FOUNDATION_AUTO_INSTALL_THIRD_PARTY=OFF.")
    endif()

    file(MAKE_DIRECTORY "${FOUNDATION_DEPS_DIR}")
    find_package(Git REQUIRED)

    if(NOT EXISTS "${FOUNDATION_VCPKG_ROOT}/.git")
        # Missing checkout metadata is not permission to erase a tool or
        # installed packages, especially at a caller-supplied path.
        file(GLOB contents "${FOUNDATION_VCPKG_ROOT}/*")
        if(contents)
            message(FATAL_ERROR
                "Foundation vcpkg checkout '${FOUNDATION_VCPKG_ROOT}' is missing .git. "
                "Refusing to replace a nonempty directory. Restore the checkout or select an empty root."
            )
        endif()
        FoundationRunThirdPartyCommand(
            "Creating the Foundation vcpkg checkout"
            "${GIT_EXECUTABLE}" init "${FOUNDATION_VCPKG_ROOT}"
        )
        FoundationRunThirdPartyCommand(
            "Registering the vcpkg repository"
            "${GIT_EXECUTABLE}" -C "${FOUNDATION_VCPKG_ROOT}"
            remote add origin https://github.com/microsoft/vcpkg.git
        )
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${FOUNDATION_VCPKG_ROOT}" rev-parse HEAD
        RESULT_VARIABLE revisionResult
        OUTPUT_VARIABLE currentRevision
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(NOT "${revisionResult}" STREQUAL "0"
        OR NOT "${currentRevision}" STREQUAL "${FOUNDATION_VCPKG_COMMIT}"
    )
        FoundationRunThirdPartyCommand(
            "Downloading the pinned vcpkg revision"
            "${GIT_EXECUTABLE}" -C "${FOUNDATION_VCPKG_ROOT}"
            fetch --depth 1 origin "${FOUNDATION_VCPKG_COMMIT}"
        )
        FoundationRunThirdPartyCommand(
            "Checking out the pinned vcpkg revision"
            "${GIT_EXECUTABLE}" -C "${FOUNDATION_VCPKG_ROOT}"
            checkout --detach "${FOUNDATION_VCPKG_COMMIT}"
        )
    endif()

    if(CMAKE_HOST_WIN32)
        set(vcpkgExecutable "${FOUNDATION_VCPKG_ROOT}/vcpkg.exe")
        _foundation_ensure_windows_vcpkg("${vcpkgExecutable}")
    else()
        set(vcpkgExecutable "${FOUNDATION_VCPKG_ROOT}/vcpkg")
        if(NOT EXISTS "${vcpkgExecutable}")
            FoundationRunThirdPartyCommand(
                "Bootstrapping Foundation vcpkg"
                "${FOUNDATION_VCPKG_ROOT}/bootstrap-vcpkg.sh" -disableMetrics
            )
        endif()
    endif()

    if(NOT EXISTS "${vcpkgExecutable}")
        message(FATAL_ERROR "Foundation vcpkg executable was not created: ${vcpkgExecutable}")
    endif()

    set(${outExecutable} "${vcpkgExecutable}" PARENT_SCOPE)
endfunction()

function(FoundationInstallThirdParty)
    if(NOT ARGN)
        return()
    endif()
    if(NOT FOUNDATION_AUTO_INSTALL_THIRD_PARTY)
        message(FATAL_ERROR
            "Third-party installation was requested while FOUNDATION_AUTO_INSTALL_THIRD_PARTY=OFF."
        )
    endif()

    file(MAKE_DIRECTORY "${FOUNDATION_DEPS_DIR}")
    file(LOCK
        "${FOUNDATION_DEPS_DIR}/vcpkg.lock"
        GUARD FUNCTION
        TIMEOUT 1200
        RESULT_VARIABLE lockResult
    )
    if(NOT "${lockResult}" STREQUAL "0")
        message(FATAL_ERROR "Foundation could not acquire the vcpkg operation lock: ${lockResult}")
    endif()

    # The function-scoped lock deliberately covers checkout, bootstrap and the
    # complete install command. Concurrent solution configurations therefore
    # cannot mutate the same vcpkg tree or installed prefix at the same time.
    FoundationEnsureVcpkg(vcpkgExecutable)
    file(MAKE_DIRECTORY "${FOUNDATION_VCPKG_BINARY_CACHE}")

    set(vcpkgOverlayArguments)
    if(IS_DIRECTORY "${FOUNDATION_ROOT}/VcpkgOverlayPorts")
        list(APPEND vcpkgOverlayArguments --overlay-ports "${FOUNDATION_ROOT}/VcpkgOverlayPorts")
    endif()
    if(NOT "${FOUNDATION_VCPKG_OVERLAY_TRIPLETS}" STREQUAL "")
        list(APPEND vcpkgOverlayArguments
            --overlay-triplets "${FOUNDATION_VCPKG_OVERLAY_TRIPLETS}"
        )
    endif()

    if((CMAKE_HOST_WIN32 OR CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
        AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
        AND EXISTS "${FOUNDATION_VCPKG_ROOT}/ports/libmariadb/portfile.cmake")
        set(crossOverlayRoot
            "${FOUNDATION_DEPS_DIR}/VcpkgCrossOverlayPorts/${VCPKG_TARGET_TRIPLET}"
        )
        set(crossMariaDbPort "${crossOverlayRoot}/libmariadb")
        file(REMOVE_RECURSE "${crossMariaDbPort}")
        file(MAKE_DIRECTORY "${crossOverlayRoot}")
        file(COPY "${FOUNDATION_VCPKG_ROOT}/ports/libmariadb/"
            DESTINATION "${crossMariaDbPort}"
        )
        set(crossMariaDbPatch
            "lunoki-windows-host-linux-symlink.patch"
        )
        file(WRITE "${crossMariaDbPort}/${crossMariaDbPatch}" [=[diff --git a/cmake/symlink.cmake b/cmake/symlink.cmake
index 8e4f57d..a4ae321 100644
--- a/cmake/symlink.cmake
+++ b/cmake/symlink.cmake
@@ -9,10 +9,16 @@ MACRO(create_symlink symlink_name target install_path)
 # According to cmake documentation symlinks work on unix systems only
 IF(UNIX)
+  IF(CMAKE_HOST_WIN32)
+    SET(lunoki_link_command copy_if_different)
+  ELSE()
+    SET(lunoki_link_command create_symlink)
+  ENDIF()
+
   # Get target components 
   ADD_CUSTOM_COMMAND(
     OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${symlink_name}
     COMMAND ${CMAKE_COMMAND} ARGS -E remove -f ${symlink_name}
-    COMMAND ${CMAKE_COMMAND} ARGS -E create_symlink $<TARGET_FILE_NAME:${target}> ${symlink_name}
+    COMMAND ${CMAKE_COMMAND} ARGS -E ${lunoki_link_command} $<TARGET_FILE_NAME:${target}> ${symlink_name}
     WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
     DEPENDS ${target}
     )
]=])
        set(crossMariaDbPortFile "${crossMariaDbPort}/portfile.cmake")
        file(READ "${crossMariaDbPortFile}" crossMariaDbPortContent)
        if(NOT crossMariaDbPortContent MATCHES "${crossMariaDbPatch}")
            string(REPLACE
                "        no-abs-path.diff"
                "        no-abs-path.diff\n        ${crossMariaDbPatch}"
                crossMariaDbPortContent
                "${crossMariaDbPortContent}"
            )
            file(WRITE
                "${crossMariaDbPortFile}"
                "${crossMariaDbPortContent}"
            )
        endif()

        set(crossLibWebSocketsPort "${crossOverlayRoot}/libwebsockets")
        file(REMOVE_RECURSE "${crossLibWebSocketsPort}")
        file(COPY "${FOUNDATION_VCPKG_ROOT}/ports/libwebsockets/"
            DESTINATION "${crossLibWebSocketsPort}"
        )
        set(crossLibWebSocketsPatch
            "lunoki-openssl3-rsa-pss.patch"
        )
        file(WRITE "${crossLibWebSocketsPort}/${crossLibWebSocketsPatch}" [=[diff --git a/lib/tls/openssl/lws-genrsa.c b/lib/tls/openssl/lws-genrsa.c
index 6ad8c7c..5c9b30f 100644
--- a/lib/tls/openssl/lws-genrsa.c
+++ b/lib/tls/openssl/lws-genrsa.c
@@ -302,7 +302,8 @@ lws_genrsa_public_verify(struct lws_genrsa_ctx *ctx, enum lws_genhash_types hash
 		if (!md)
 			return -1;
 
-#if defined(LWS_HAVE_RSA_verify_pss_mgf1)
+#if defined(LWS_HAVE_RSA_verify_pss_mgf1) && \
+	(!defined(OPENSSL_VERSION_MAJOR) || OPENSSL_VERSION_MAJOR < 3)
 		n = RSA_verify_pss_mgf1(ctx->rsa, in, SSL_SIZE_CAST(h), md, NULL, -1,
 					(uint8_t *)sig,
 #else
]=])
        set(crossLibWebSocketsPortFile
            "${crossLibWebSocketsPort}/portfile.cmake"
        )
        file(READ
            "${crossLibWebSocketsPortFile}"
            crossLibWebSocketsPortContent
        )
        if(NOT crossLibWebSocketsPortContent MATCHES
            "${crossLibWebSocketsPatch}")
            string(REPLACE
                "        export-include-path.patch"
                "        export-include-path.patch\n        ${crossLibWebSocketsPatch}"
                crossLibWebSocketsPortContent
                "${crossLibWebSocketsPortContent}"
            )
            file(WRITE
                "${crossLibWebSocketsPortFile}"
                "${crossLibWebSocketsPortContent}"
            )
        endif()

        # libssh2's configure-time symbol probe links against Zig's complete
        # libc shim and can therefore report explicit_bzero even when the
        # selected glibc baseline (2.17) does not export it at runtime. Pin the
        # result off for this cross triplet so libssh2 uses its portable
        # volatile-memory fallback instead of producing a binary with a newer
        # glibc requirement.
        set(crossLibSsh2Port "${crossOverlayRoot}/libssh2")
        file(REMOVE_RECURSE "${crossLibSsh2Port}")
        file(COPY "${FOUNDATION_VCPKG_ROOT}/ports/libssh2/"
            DESTINATION "${crossLibSsh2Port}"
        )
        set(crossLibSsh2PortFile "${crossLibSsh2Port}/portfile.cmake")
        file(READ "${crossLibSsh2PortFile}" crossLibSsh2PortContent)
        if(NOT crossLibSsh2PortContent MATCHES
            "HAVE_EXPLICIT_BZERO:INTERNAL=0")
            string(REPLACE
                "        -DENABLE_DEBUG_LOGGING=OFF"
                "        -DENABLE_DEBUG_LOGGING=OFF\n        -DHAVE_EXPLICIT_BZERO:INTERNAL=0"
                crossLibSsh2PortContent
                "${crossLibSsh2PortContent}"
            )
            file(WRITE
                "${crossLibSsh2PortFile}"
                "${crossLibSsh2PortContent}"
            )
        endif()
        list(PREPEND vcpkgOverlayArguments
            --overlay-ports "${crossOverlayRoot}"
        )
    endif()

    set(vcpkgBuildEnvironment
        "VCPKG_DEFAULT_BINARY_CACHE=${FOUNDATION_VCPKG_BINARY_CACHE}"
    )
    if(CMAKE_HOST_WIN32 AND NOT DEFINED ENV{VCPKG_DOWNLOADS})
        _foundation_windows_vcpkg_downloads(downloads)
        if(NOT "${downloads}" STREQUAL "")
            list(APPEND vcpkgBuildEnvironment "VCPKG_DOWNLOADS=${downloads}")
        endif()
    endif()
    if(APPLE)
        # Apple Clang treats /usr/local/include as an implicit system search
        # directory.  A developer-installed package there can otherwise win
        # over vcpkg's `-isystem` include directory while a port is compiling,
        # mixing headers from one ABI/version with Foundation's pinned libraries.
        # Keep solution-owned headers ahead of implicit system directories for
        # every vcpkg build launched by Foundation.
        set(lunokiVcpkgPrivateInclude
            "${FOUNDATION_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include"
        )
        set(lunokiVcpkgCFlags "$ENV{CFLAGS}")
        set(lunokiVcpkgCxxFlags "$ENV{CXXFLAGS}")
        string(APPEND lunokiVcpkgCFlags " -I${lunokiVcpkgPrivateInclude}")
        string(APPEND lunokiVcpkgCxxFlags " -I${lunokiVcpkgPrivateInclude}")
        string(STRIP "${lunokiVcpkgCFlags}" lunokiVcpkgCFlags)
        string(STRIP "${lunokiVcpkgCxxFlags}" lunokiVcpkgCxxFlags)
        list(APPEND vcpkgBuildEnvironment
            "CFLAGS=${lunokiVcpkgCFlags}"
            "CXXFLAGS=${lunokiVcpkgCxxFlags}"
        )
    endif()

    FoundationRunThirdPartyCommand(
        "Installing Foundation third-party packages: ${ARGN}"
        "${CMAKE_COMMAND}" -E env
        ${vcpkgBuildEnvironment}
        "${vcpkgExecutable}" install ${ARGN}
        --triplet "${VCPKG_TARGET_TRIPLET}"
        ${vcpkgOverlayArguments}
    )
endfunction()

# Installs a package set into an explicit, solution-owned triplet without
# changing the triplet used by the rest of the current CMake configure. This
# is primarily used by plugins whose linkage model intentionally differs from
# Foundation's normal static third-party dependency policy.
function(FoundationInstallThirdPartyForTriplet targetTriplet overlayTriplets)
    if("${targetTriplet}" STREQUAL "")
        message(FATAL_ERROR
            "FoundationInstallThirdPartyForTriplet requires a target triplet."
        )
    endif()
    if(NOT ARGN)
        return()
    endif()

    set(VCPKG_TARGET_TRIPLET "${targetTriplet}")
    set(FOUNDATION_VCPKG_OVERLAY_TRIPLETS "${overlayTriplets}")
    FoundationInstallThirdParty(${ARGN})
endfunction()

function(FoundationResolveFoundationThirdParty)
    set(vcpkgPrefix "${FOUNDATION_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")

    if(FOUNDATION_AUTO_INSTALL_THIRD_PARTY)
        get_property(dependenciesInstalled GLOBAL PROPERTY FOUNDATION_FOUNDATION_DEPS_INSTALLED)
        if(NOT dependenciesInstalled)
            FoundationInstallThirdParty(
                libssh2
                curl
                libmariadb
                hiredis
                libwebsockets
                openssl
                zlib
                boost-container
                boost-interprocess
            )
            set_property(GLOBAL PROPERTY FOUNDATION_FOUNDATION_DEPS_INSTALLED TRUE)
        endif()
    elseif(NOT IS_DIRECTORY "${vcpkgPrefix}")
        message(FATAL_ERROR
            "FOUNDATION_AUTO_INSTALL_THIRD_PARTY=OFF and the preinstalled dependency prefix is missing: "
            "${vcpkgPrefix}. Populate it externally or set FOUNDATION_VCPKG_ROOT/VCPKG_TARGET_TRIPLET."
        )
    endif()

    list(PREPEND CMAKE_PREFIX_PATH "${vcpkgPrefix}")
    set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" PARENT_SCOPE)
    # BoostConfig resolves components through nested find_package calls.
    # Reset only their auto-discovered entries rooted in our previous prefix.
    set(previousPrefix "$CACHE{FOUNDATION_VCPKG_PREFIX}")
    if(previousPrefix AND NOT previousPrefix STREQUAL vcpkgPrefix)
        get_cmake_property(componentDirs CACHE_VARIABLES)
        list(FILTER componentDirs INCLUDE REGEX "^boost_.+_DIR$")
        foreach(entry IN LISTS componentDirs)
            cmake_path(IS_PREFIX previousPrefix "$CACHE{${entry}}" NORMALIZE wasInPrefix)
            string(REGEX REPLACE "_DIR$" "" package "${entry}")
            get_property(help CACHE "${entry}" PROPERTY HELPSTRING)
            if(wasInPrefix AND help STREQUAL "The directory containing a CMake configuration file for ${package}.")
                unset(${entry} CACHE)
            endif()
        endforeach()
    endif()
    set(
        FOUNDATION_VCPKG_PREFIX
        "${vcpkgPrefix}"
        CACHE INTERNAL
        "Foundation vcpkg prefix."
        FORCE
    )

    # find_package creates directory-scoped imported targets. This resolver is
    # intentionally executed for every consuming directory; only installation
    # is globally de-duplicated. Sibling projects therefore receive valid local
    # package targets instead of inheriting unusable names from another sibling.
    foreach(cacheVariable
        CURL_DIR
        LIB_EAY_DEBUG
        LIB_EAY_RELEASE
        OPENSSL_APPLINK_SOURCE
        OPENSSL_INCLUDE_DIR
        OPENSSL_ROOT_DIR
        OpenSSL_DIR
        SSL_EAY_DEBUG
        SSL_EAY_RELEASE
        ZLIB_INCLUDE_DIR
        ZLIB_LIBRARY_DEBUG
        ZLIB_LIBRARY_RELEASE
        ZLIB_ROOT
        libssh2_DIR
        unofficial-libmariadb_DIR
        hiredis_DIR
        libwebsockets_DIR
        Boost_DIR
    )
        unset(${cacheVariable} CACHE)
    endforeach()

    find_package(OpenSSL CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(libssh2 CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(CURL CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(unofficial-libmariadb CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(hiredis CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(libwebsockets CONFIG REQUIRED PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)
    find_package(Boost CONFIG REQUIRED COMPONENTS container interprocess PATHS "${vcpkgPrefix}" NO_DEFAULT_PATH)

    # Xcode and Visual Studio generate RelWithDebInfo and MinSizeRel by default.
    # Depending on the vcpkg OpenSSL config path, the imported targets expose
    # either a Release location or only a configuration-less location. The
    # directory-level Release mapping is invalid for the latter and makes CMake
    # ignore an otherwise usable IMPORTED_LOCATION, so choose the mapping from
    # the actual target properties.
    foreach(openSslTarget IN ITEMS OpenSSL::SSL OpenSSL::Crypto)
        if(TARGET "${openSslTarget}")
            get_target_property(
                openSslReleaseLocation
                "${openSslTarget}"
                IMPORTED_LOCATION_RELEASE
            )
            if(openSslReleaseLocation)
                set_target_properties("${openSslTarget}" PROPERTIES
                    MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
                    MAP_IMPORTED_CONFIG_MINSIZEREL Release
                )
            else()
                get_target_property(
                    openSslGenericLocation
                    "${openSslTarget}"
                    IMPORTED_LOCATION
                )
                if(NOT openSslGenericLocation)
                    message(FATAL_ERROR
                        "${openSslTarget} has neither a Release nor a "
                        "configuration-less imported location."
                    )
                endif()
                set_target_properties("${openSslTarget}" PROPERTIES
                    MAP_IMPORTED_CONFIG_RELWITHDEBINFO ""
                    MAP_IMPORTED_CONFIG_MINSIZEREL ""
                )
            endif()
        endif()
    endforeach()

    if(TARGET libssh2::libssh2)
        set(libSsh2Target libssh2::libssh2)
    elseif(TARGET Libssh2::libssh2)
        set(libSsh2Target Libssh2::libssh2)
    else()
        message(FATAL_ERROR "Foundation could not resolve the libssh2 target.")
    endif()

    if(TARGET CURL::libcurl)
        set(curlTarget CURL::libcurl)
    else()
        message(FATAL_ERROR "Foundation could not resolve the libcurl target.")
    endif()

    if(TARGET unofficial::libmariadb)
        set(mariaDbTarget unofficial::libmariadb)
    else()
        message(FATAL_ERROR "Foundation could not resolve the MariaDB Connector/C target.")
    endif()

    if(TARGET hiredis::hiredis)
        set(hiredisTarget hiredis::hiredis)
    elseif(TARGET hiredis)
        set(hiredisTarget hiredis)
    else()
        message(FATAL_ERROR "Foundation could not resolve the hiredis target.")
    endif()

    if(TARGET websockets_shared)
        set(webSocketsTarget websockets_shared)
    elseif(TARGET websockets)
        set(webSocketsTarget websockets)
    elseif(TARGET libwebsockets::websockets)
        set(webSocketsTarget libwebsockets::websockets)
    else()
        message(FATAL_ERROR "Foundation could not resolve the libwebsockets target.")
    endif()

    if(NOT TARGET OpenSSL::SSL OR NOT TARGET OpenSSL::Crypto)
        message(FATAL_ERROR "Foundation could not resolve the OpenSSL runtime targets.")
    endif()
    if(NOT TARGET Boost::container OR NOT TARGET Boost::interprocess)
        message(FATAL_ERROR "Foundation could not resolve the required Boost targets.")
    endif()

    get_property(explicitRuntimeTargets GLOBAL PROPERTY FOUNDATION_EXPLICIT_RUNTIME_TARGETS)

    if(WIN32)
        set(debugZlibRuntime "${vcpkgPrefix}/debug/bin/zd.dll")
        set(releaseZlibRuntime "${vcpkgPrefix}/bin/z.dll")
        set(debugZlibLibrary "${vcpkgPrefix}/debug/lib/zd.lib")
        set(releaseZlibLibrary "${vcpkgPrefix}/lib/z.lib")
        if(NOT EXISTS "${debugZlibRuntime}"
            OR NOT EXISTS "${releaseZlibRuntime}"
            OR NOT EXISTS "${debugZlibLibrary}"
            OR NOT EXISTS "${releaseZlibLibrary}")
            message(FATAL_ERROR "Foundation could not find the zlib runtime DLLs.")
        endif()

        set(zlibRuntimeTarget FoundationZlibRuntime)
        if(NOT TARGET "${zlibRuntimeTarget}")
            add_library(${zlibRuntimeTarget} SHARED IMPORTED GLOBAL)
            set_target_properties(${zlibRuntimeTarget} PROPERTIES
                IMPORTED_LOCATION_DEBUG "${debugZlibRuntime}"
                IMPORTED_LOCATION_RELEASE "${releaseZlibRuntime}"
                IMPORTED_LOCATION_RELWITHDEBINFO "${releaseZlibRuntime}"
                IMPORTED_LOCATION_MINSIZEREL "${releaseZlibRuntime}"
                IMPORTED_IMPLIB_DEBUG "${debugZlibLibrary}"
                IMPORTED_IMPLIB_RELEASE "${releaseZlibLibrary}"
                IMPORTED_IMPLIB_RELWITHDEBINFO "${releaseZlibLibrary}"
                IMPORTED_IMPLIB_MINSIZEREL "${releaseZlibLibrary}"
                INTERFACE_INCLUDE_DIRECTORIES "${vcpkgPrefix}/include"
            )
        endif()
        list(APPEND explicitRuntimeTargets "${zlibRuntimeTarget}")

        set(debugLibUvRuntime "${vcpkgPrefix}/debug/bin/uv.dll")
        set(releaseLibUvRuntime "${vcpkgPrefix}/bin/uv.dll")
        if(NOT EXISTS "${debugLibUvRuntime}" OR NOT EXISTS "${releaseLibUvRuntime}")
            message(FATAL_ERROR "Foundation could not find the libuv runtime DLLs required by libwebsockets.")
        endif()

        set(libUvRuntimeTarget FoundationLibUvRuntime)
        if(NOT TARGET "${libUvRuntimeTarget}")
            add_library(${libUvRuntimeTarget} SHARED IMPORTED GLOBAL)
            set_target_properties(${libUvRuntimeTarget} PROPERTIES
                IMPORTED_LOCATION_DEBUG "${debugLibUvRuntime}"
                IMPORTED_LOCATION_RELEASE "${releaseLibUvRuntime}"
                IMPORTED_LOCATION_RELWITHDEBINFO "${releaseLibUvRuntime}"
                IMPORTED_LOCATION_MINSIZEREL "${releaseLibUvRuntime}"
            )
        endif()
        list(APPEND explicitRuntimeTargets "${libUvRuntimeTarget}")

        foreach(runtimeLibrary IN ITEMS ssl crypto)
            file(GLOB debugRuntimeFiles "${vcpkgPrefix}/debug/bin/lib${runtimeLibrary}-*.dll")
            file(GLOB releaseRuntimeFiles "${vcpkgPrefix}/bin/lib${runtimeLibrary}-*.dll")
            list(SORT debugRuntimeFiles)
            list(SORT releaseRuntimeFiles)
            list(LENGTH debugRuntimeFiles debugRuntimeFileCount)
            list(LENGTH releaseRuntimeFiles releaseRuntimeFileCount)
            if(debugRuntimeFileCount EQUAL 0 OR releaseRuntimeFileCount EQUAL 0)
                message(FATAL_ERROR "Foundation could not find the OpenSSL ${runtimeLibrary} runtime DLLs.")
            endif()

            list(GET debugRuntimeFiles -1 debugRuntimeFile)
            list(GET releaseRuntimeFiles -1 releaseRuntimeFile)
            set(runtimeTarget "FoundationOpenSsl${runtimeLibrary}Runtime")
            if(NOT TARGET "${runtimeTarget}")
                add_library(${runtimeTarget} SHARED IMPORTED GLOBAL)
                set_target_properties(${runtimeTarget} PROPERTIES
                    IMPORTED_LOCATION_DEBUG "${debugRuntimeFile}"
                    IMPORTED_LOCATION_RELEASE "${releaseRuntimeFile}"
                    IMPORTED_LOCATION_RELWITHDEBINFO "${releaseRuntimeFile}"
                    IMPORTED_LOCATION_MINSIZEREL "${releaseRuntimeFile}"
                )
            endif()
            list(APPEND explicitRuntimeTargets "${runtimeTarget}")
        endforeach()
    endif()

    list(REMOVE_DUPLICATES explicitRuntimeTargets)
    set_property(GLOBAL PROPERTY FOUNDATION_EXPLICIT_RUNTIME_TARGETS "${explicitRuntimeTargets}")

    set(FOUNDATION_LIBSSH2_TARGET "${libSsh2Target}" PARENT_SCOPE)
    set(FOUNDATION_CURL_TARGET "${curlTarget}" PARENT_SCOPE)
    set(FOUNDATION_MARIADB_TARGET "${mariaDbTarget}" PARENT_SCOPE)
    set(FOUNDATION_HIREDIS_TARGET "${hiredisTarget}" PARENT_SCOPE)
    set(FOUNDATION_LIBWEBSOCKETS_TARGET "${webSocketsTarget}" PARENT_SCOPE)
    set(FOUNDATION_OPENSSL_TARGETS OpenSSL::SSL OpenSSL::Crypto PARENT_SCOPE)
    set(FOUNDATION_BOOST_TARGETS Boost::container Boost::interprocess PARENT_SCOPE)
endfunction()

function(FoundationDeployRuntimeDependencies targetName)
    if(NOT TARGET "${targetName}")
        message(FATAL_ERROR "Cannot deploy runtime dependencies for missing target: ${targetName}")
    endif()

    get_target_property(
        runtimeDeploymentConfigured
        ${targetName}
        FOUNDATION_RUNTIME_DEPLOYMENT_CONFIGURED
    )
    if(runtimeDeploymentConfigured)
        return()
    endif()
    set_property(
        TARGET ${targetName}
        PROPERTY FOUNDATION_RUNTIME_DEPLOYMENT_CONFIGURED TRUE
    )

    if(WIN32)
        get_property(
            msvcSystemRuntimeLibraries
            GLOBAL
            PROPERTY FOUNDATION_MSVC_SYSTEM_RUNTIME_LIBS
        )
        if(MSVC AND NOT msvcSystemRuntimeLibraries)
            message(FATAL_ERROR
                "MSVC runtime deployment is unavailable for target: "
                "${targetName}"
            )
        endif()
        set(msvcSystemRuntimeNames)
        foreach(runtimeLibrary IN LISTS msvcSystemRuntimeLibraries)
            get_filename_component(runtimeName "${runtimeLibrary}" NAME)
            list(APPEND msvcSystemRuntimeNames "${runtimeName}")
        endforeach()

        # Pass lists as single arguments so cmd can chain the post-build commands.
        add_custom_command(TARGET ${targetName} POST_BUILD
            COMMAND "${CMAKE_COMMAND}"
                "-DFOUNDATION_RUNTIME_FILES=$<TARGET_RUNTIME_DLLS:${targetName}>"
                "-DFOUNDATION_RUNTIME_DIRECTORY=$<TARGET_FILE_DIR:${targetName}>"
                -P
                "${FOUNDATION_ROOT}/CMake/FoundationCopyRuntimeDependencies.cmake"
            VERBATIM
        )

        get_property(explicitRuntimeTargets GLOBAL PROPERTY FOUNDATION_EXPLICIT_RUNTIME_TARGETS)
        foreach(runtimeTarget IN LISTS explicitRuntimeTargets)
            if(TARGET "${runtimeTarget}")
                add_custom_command(TARGET ${targetName} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE:${runtimeTarget}>
                        $<TARGET_FILE_DIR:${targetName}>
                    VERBATIM
                )
            endif()
        endforeach()

        if(MSVC)
            add_custom_command(TARGET ${targetName} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${msvcSystemRuntimeLibraries}
                    $<TARGET_FILE_DIR:${targetName}>
                COMMAND_EXPAND_LISTS
                VERBATIM
            )
        endif()

        get_target_property(runtimeTargetType ${targetName} TYPE)
        if("${runtimeTargetType}" STREQUAL "EXECUTABLE")
            set(runtimeDependencyToolArguments)
            if(MSVC)
                get_filename_component(compilerDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
                find_program(foundationDumpbin NAMES dumpbin HINTS "${compilerDirectory}" NO_CACHE)
                if(foundationDumpbin)
                    list(APPEND runtimeDependencyToolArguments
                        "-DCMAKE_GET_RUNTIME_DEPENDENCIES_TOOL=dumpbin"
                        "-DCMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND=${foundationDumpbin}")
                endif()
            elseif(CMAKE_OBJDUMP)
                list(APPEND runtimeDependencyToolArguments
                    "-DCMAKE_GET_RUNTIME_DEPENDENCIES_TOOL=objdump"
                    "-DCMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND=${CMAKE_OBJDUMP}")
            endif()
            add_custom_command(TARGET ${targetName} POST_BUILD
                COMMAND "${CMAKE_COMMAND}"
                    "-DFOUNDATION_RUNTIME_BINARY=$<TARGET_FILE:${targetName}>"
                    "-DFOUNDATION_RUNTIME_DIRECTORY=$<TARGET_FILE_DIR:${targetName}>"
                    "-DFOUNDATION_REQUIRED_APP_LOCAL_RUNTIME_FILES=${msvcSystemRuntimeNames}"
                    ${runtimeDependencyToolArguments}
                    -P
                    "${FOUNDATION_ROOT}/CMake/FoundationValidateRuntimeDependencies.cmake"
                COMMENT
                    "Validating runtime dependencies for ${targetName}"
                VERBATIM
            )
        endif()
    endif()
endfunction()
