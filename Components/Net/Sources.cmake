set(NET_RUNTIME_SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/Net.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Tcper.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Udp.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/UdpWorker.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/UdpIo.cpp"
)
if(WIN32)
    list(APPEND NET_RUNTIME_SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/Windows/Net.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/Windows/Tcper.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/Windows/Accepter.cpp")
elseif(APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND NET_RUNTIME_SOURCES "${CMAKE_CURRENT_LIST_DIR}/Posix/Net.cpp")
    if(APPLE)
        list(APPEND NET_RUNTIME_SOURCES "${CMAKE_CURRENT_LIST_DIR}/MacOS/Net.cpp")
    else()
        list(APPEND NET_RUNTIME_SOURCES "${CMAKE_CURRENT_LIST_DIR}/Linux/Net.cpp")
    endif()
else()
    message(FATAL_ERROR "Foundation Net does not support platform '${CMAKE_SYSTEM_NAME}'.")
endif()
