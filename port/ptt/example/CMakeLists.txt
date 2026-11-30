# Example PTT port: the contract written with the C11 standard library only (a template for new platforms). Defines the
# library target opennmsmodem_port_ptt (the contract is port/ptt/opennmsmodem_port_ptt.h). Select it with
# -DOPENNMSMODEM_PTT_PORT=example.

add_library(opennmsmodem_port_ptt STATIC ${CMAKE_CURRENT_LIST_DIR}/port_ptt_example.c)
target_include_directories(opennmsmodem_port_ptt PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(opennmsmodem_port_ptt PRIVATE opennmsmodem_flags)
