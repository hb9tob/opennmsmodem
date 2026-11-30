# Windows PTT port: serial RTS and DTR (EscapeCommFunction), CM108 GPIO (SetupAPI and the HID write) and rigctld (Winsock).
# Defines the library target opennmsmodem_port_ptt (the contract is port/ptt/opennmsmodem_port_ptt.h). It needs only the
# libraries of MinGW-w64: no extra package.

add_library(opennmsmodem_port_ptt STATIC ${CMAKE_CURRENT_LIST_DIR}/port_ptt_windows.c ${CMAKE_CURRENT_LIST_DIR}/ptt_serial_windows.c
            ${CMAKE_CURRENT_LIST_DIR}/ptt_cm108_windows.c ${CMAKE_CURRENT_LIST_DIR}/ptt_rigctld_windows.c)
target_include_directories(opennmsmodem_port_ptt PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(opennmsmodem_port_ptt PUBLIC modemcommon ws2_32 setupapi PRIVATE opennmsmodem_flags)
