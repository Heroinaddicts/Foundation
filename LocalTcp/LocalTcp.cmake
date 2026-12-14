include_guard(GLOBAL)

add_library(FoundationLocalTcp STATIC
    "${CMAKE_CURRENT_LIST_DIR}/LocalTcp.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/include/Foundation/LocalTcp.h"
)
add_library(Foundation::LocalTcp ALIAS FoundationLocalTcp)
target_include_directories(FoundationLocalTcp PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
target_compile_features(FoundationLocalTcp PUBLIC cxx_std_20)
set_target_properties(FoundationLocalTcp PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/FoundationLocalTcp/$<CONFIG>"
)
if(WIN32)
    target_link_libraries(FoundationLocalTcp PRIVATE ws2_32)
endif()
