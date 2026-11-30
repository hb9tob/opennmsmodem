# Windows network port: non-blocking Winsock2 sockets with an exclusive bind, the owner lookup of local clients through the
# TCP connection table (iphlpapi) and the monotonic clock. Defines the library target opennmsmodem_port_network (the contract
# is port/network/opennmsmodem_port_network.h).

add_library(opennmsmodem_port_network STATIC ${CMAKE_CURRENT_LIST_DIR}/port_network_windows.c)
target_include_directories(opennmsmodem_port_network PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(opennmsmodem_port_network PUBLIC ws2_32 iphlpapi advapi32 PRIVATE opennmsmodem_port_system opennmsmodem_flags)
