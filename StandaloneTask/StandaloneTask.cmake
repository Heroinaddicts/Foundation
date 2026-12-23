include_guard(GLOBAL)

function(FoundationAddStandaloneTask)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
    add_library(FoundationStandaloneTask STATIC
        "${root}/StandaloneTask/include/Foundation/StandaloneTask.h"
        "${root}/StandaloneTask/StandaloneTask.cpp"
        "${root}/Components/Task/TaskManager.cpp"
        "${root}/Components/Task/TaskGroup.cpp"
        "${root}/Utils/ThreadRuntime.cpp")
    add_library(Foundation::StandaloneTask ALIAS FoundationStandaloneTask)
    target_include_directories(FoundationStandaloneTask
        PUBLIC "${root}/StandaloneTask/include" "${root}/FoundationApi" "${root}/Utils"
        PRIVATE "${root}/Components" "${root}/Components/Interface")
    # Do not inherit the full utilities archive from a parent link_libraries().
    set_property(TARGET FoundationStandaloneTask PROPERTY LINK_LIBRARIES)
    set_property(TARGET FoundationStandaloneTask PROPERTY INTERFACE_LINK_LIBRARIES)
    target_compile_features(FoundationStandaloneTask PUBLIC cxx_std_20)
    target_compile_definitions(FoundationStandaloneTask PUBLIC
        "$<$<PLATFORM_ID:Windows>:WIN32>"
        "$<$<PLATFORM_ID:Windows>:NOMINMAX>"
        "$<$<PLATFORM_ID:Darwin>:FOUNDATION_MACOS>"
        "$<$<PLATFORM_ID:Linux>:Linux>")
    if(MSVC)
        target_compile_options(FoundationStandaloneTask PUBLIC /utf-8 /Zc:preprocessor)
    endif()
    if(NOT WIN32)
        find_package(Threads REQUIRED)
        target_link_libraries(FoundationStandaloneTask PRIVATE Threads::Threads)
    endif()
    set_target_properties(FoundationStandaloneTask PROPERTIES
        UNITY_BUILD OFF
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/FoundationStandaloneTask/$<CONFIG>")
endfunction()

FoundationAddStandaloneTask()
