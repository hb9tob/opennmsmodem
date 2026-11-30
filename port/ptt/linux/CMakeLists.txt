# Linux PTT port: serial RTS and DTR (termios and the modem-control ioctls), CM108 GPIO (hidraw), the GPIO character device
# and rigctld (TCP). Defines the library target opennmsmodem_port_ptt (the contract is port/ptt/opennmsmodem_port_ptt.h). It
# needs only the kernel headers and the C library: no extra package.

add_library(opennmsmodem_port_ptt STATIC ${CMAKE_CURRENT_LIST_DIR}/port_ptt_linux.c ${CMAKE_CURRENT_LIST_DIR}/ptt_serial_linux.c
            ${CMAKE_CURRENT_LIST_DIR}/ptt_cm108_linux.c ${CMAKE_CURRENT_LIST_DIR}/ptt_gpio_linux.c ${CMAKE_CURRENT_LIST_DIR}/ptt_rigctld_linux.c)
target_include_directories(opennmsmodem_port_ptt PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(opennmsmodem_port_ptt PUBLIC modemcommon PRIVATE opennmsmodem_flags)
