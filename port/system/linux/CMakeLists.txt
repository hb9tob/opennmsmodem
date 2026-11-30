# Linux system port: POSIX clocks, SCHED_FIFO and CPU affinity, signals with an alternate stack, the flock() PID-file
# lock, safe file opening and the fork()-based release helper. Defines the library target opennmsmodem_port_system (the
# contract is port/system/opennmsmodem_port_system.h).

add_library(opennmsmodem_port_system STATIC ${CMAKE_CURRENT_LIST_DIR}/port_system_linux.c ${CMAKE_CURRENT_LIST_DIR}/helper_linux.c)
target_include_directories(opennmsmodem_port_system PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(opennmsmodem_port_system PUBLIC Threads::Threads PRIVATE opennmsmodem_flags)
