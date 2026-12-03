include_guard(GLOBAL)

# A parent can set FOUNDATION_BIN_DIR before add_subdirectory(Foundation) or
# before including the SDK. Relative overrides use the top-level source directory.
function(FoundationGetBinDirectory outVariable)
    if("${FOUNDATION_BIN_DIR}" STREQUAL "")
        get_filename_component(binDirectory "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../Bin" ABSOLUTE)
    else()
        get_filename_component(binDirectory "${FOUNDATION_BIN_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    endif()
    set(${outVariable} "${binDirectory}" PARENT_SCOPE)
endfunction()
