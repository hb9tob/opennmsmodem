# Example audio port: the loop-back driver "loop", written in plain C11 with no hardware and no operating system API.
# Select it with -DOPENNMSMODEM_AUDIO_PORT=example. It is the template for a new port: see port_audio_example.c.

add_library(opennmsmodem_port_audio STATIC ${CMAKE_CURRENT_LIST_DIR}/port_audio_example.c)
target_include_directories(opennmsmodem_port_audio PUBLIC ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(opennmsmodem_port_audio PUBLIC m)
