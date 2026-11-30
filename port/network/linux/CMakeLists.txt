# Linux network port: non-blocking BSD sockets, the owner lookup of local clients (sock_diag, /proc/net/tcp) and the
# monotonic clock. Defines the library target opennmsmodem_port_network (the contract is
# port/network/opennmsmodem_port_network.h).

add_library(opennmsmodem_port_network STATIC ${CMAKE_CURRENT_LIST_DIR}/port_network_linux.c ${CMAKE_CURRENT_LIST_DIR}/peer_linux.c)
target_include_directories(opennmsmodem_port_network PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(opennmsmodem_port_network PRIVATE opennmsmodem_flags)
