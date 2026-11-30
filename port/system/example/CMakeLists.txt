# Example system port: the contract written with the C11 standard library only (a template for new platforms). Defines the
# library target opennmsmodem_port_system (the contract is port/system/opennmsmodem_port_system.h).

add_library(opennmsmodem_port_system STATIC ${CMAKE_CURRENT_LIST_DIR}/port_system_example.c)
target_include_directories(opennmsmodem_port_system PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(opennmsmodem_port_system PUBLIC Threads::Threads PRIVATE opennmsmodem_flags)
