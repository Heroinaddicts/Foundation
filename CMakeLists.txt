cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_LIST_DIR}/ParallelBuild.cmake")

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(Foundation VERSION 0.1 LANGUAGES CXX)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/Foundation.cmake")

if(APPLE AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    option(FOUNDATION_BUILD_MAC_CHECKS "Build standalone macOS regression checks" OFF)
    if(FOUNDATION_BUILD_MAC_CHECKS)
        enable_testing()
        add_executable(FoundationMacPlatform Tests/MacPlatform.cpp)
        target_link_libraries(FoundationMacPlatform PRIVATE Foundation::FoundationApi)
        add_dependencies(FoundationMacPlatform Foundation)
        add_test(NAME FoundationMacPlatform COMMAND FoundationMacPlatform "$<TARGET_FILE_DIR:Foundation>")

        add_executable(FoundationMacDetachedProcess Tests/MacDetachedProcess.cpp)
        target_link_libraries(FoundationMacDetachedProcess PRIVATE Foundation::UtilsApi)
        add_test(NAME FoundationMacDetachedProcess COMMAND FoundationMacDetachedProcess)

        set_tests_properties(FoundationMacPlatform FoundationMacDetachedProcess PROPERTIES
            ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" TIMEOUT 40)
    endif()
endif()
