# Windows audio port: the WASAPI driver (shared mode, event driven), the monotonic clock and timer, and the WAV capture
# recorder. Defines the library target opennmsmodem_port_audio (the contract is port/audio/opennmsmodem_port_audio.h).

add_library(opennmsmodem_port_audio STATIC ${CMAKE_CURRENT_LIST_DIR}/port_audio_windows.c ${CMAKE_CURRENT_LIST_DIR}/audio_wasapi.c
                                           ${CMAKE_CURRENT_LIST_DIR}/../common/recorder_wav.c)
target_include_directories(opennmsmodem_port_audio PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/../common)
target_link_libraries(opennmsmodem_port_audio PUBLIC modemcommon m ole32 uuid oleaut32)
