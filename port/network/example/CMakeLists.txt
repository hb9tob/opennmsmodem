# Example network port: the host servers on an in-memory network, in plain C11 with no operating system API.
# Select it with -DOPENNMSMODEM_NETWORK_PORT=example. It is the template for a new port: see port_network_example.c.

add_library(opennmsmodem_port_network STATIC ${CMAKE_CURRENT_LIST_DIR}/port_network_example.c)
target_include_directories(opennmsmodem_port_network PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. ${CMAKE_CURRENT_LIST_DIR})
