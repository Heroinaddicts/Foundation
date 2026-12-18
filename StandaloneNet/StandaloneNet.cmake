include_guard(GLOBAL)

function(FoundationAddStandaloneNet)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
    include("${root}/Components/Net/Sources.cmake")
    add_library(FoundationStandaloneNet STATIC
        "${root}/StandaloneNet/include/Foundation/StandaloneNet.h"
        "${root}/StandaloneNet/StandaloneNet.cpp"
        "${root}/Utils/ThreadRuntime.cpp"
        ${NET_RUNTIME_SOURCES})
    add_library(Foundation::StandaloneNet ALIAS FoundationStandaloneNet)
    target_include_directories(FoundationStandaloneNet
        PUBLIC "${root}/StandaloneNet/include" "${root}/FoundationApi" "${root}/Utils"
        PRIVATE "${root}/Components" "${root}/Components/Interface")
    target_compile_features(FoundationStandaloneNet PUBLIC cxx_std_20)
    # UtilsBuild may set a directory-wide link_libraries(Foundation::Utils).
    # This target only needs the worker primitives compiled above.
    set_property(TARGET FoundationStandaloneNet PROPERTY LINK_LIBRARIES)
    set_property(TARGET FoundationStandaloneNet PROPERTY INTERFACE_LINK_LIBRARIES)
    if(NOT WIN32)
        find_package(Threads REQUIRED)
        target_link_libraries(FoundationStandaloneNet PRIVATE Threads::Threads)
    endif()
    set_target_properties(FoundationStandaloneNet PROPERTIES
        UNITY_BUILD OFF
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/FoundationStandaloneNet/$<CONFIG>")
    if(WIN32)
        target_compile_definitions(FoundationStandaloneNet PUBLIC WIN32 NOMINMAX)
        target_link_libraries(FoundationStandaloneNet PRIVATE ws2_32 mswsock)
        if(MSVC)
            target_compile_options(FoundationStandaloneNet PUBLIC /utf-8 /Zc:preprocessor)
        endif()
    elseif(APPLE)
        target_compile_definitions(FoundationStandaloneNet PRIVATE FOUNDATION_MACOS)
    else()
        target_compile_definitions(FoundationStandaloneNet PRIVATE Linux)
    endif()
endfunction()

FoundationAddStandaloneNet()
