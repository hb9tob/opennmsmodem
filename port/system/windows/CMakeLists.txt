# Windows system port (MinGW-w64): QueryPerformanceCounter, thread priorities with the multimedia class scheduler, console
# control events, the share-mode lock of the PID file and a release helper that is another instance of the executable.
# Defines the library target opennmsmodem_port_system (the contract is port/system/opennmsmodem_port_system.h).

add_library(opennmsmodem_port_system STATIC ${CMAKE_CURRENT_LIST_DIR}/port_system_windows.c ${CMAKE_CURRENT_LIST_DIR}/helper_windows.c)
target_include_directories(opennmsmodem_port_system PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(opennmsmodem_port_system PUBLIC Threads::Threads avrt psapi advapi32 PRIVATE opennmsmodem_flags)
