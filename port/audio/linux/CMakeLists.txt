# Linux audio port: ALSA and PulseAudio / PipeWire drivers, the monotonic clock and the WAV capture recorder.
# Defines the library target opennmsmodem_port_audio (the contract is port/audio/opennmsmodem_port_audio.h) and the
# variable OPENNMSMODEM_PORT_AUDIO_CLI_CASES with the command-line checks of the drivers that were built.

option(OPENNMSMODEM_ALSA "Build the ALSA audio backend" ON)
set(OPENNMSMODEM_PULSE "AUTO" CACHE STRING "Build the PulseAudio / PipeWire (pipewire-pulse) audio backend: AUTO (when libpulse is found), ON or OFF")
set_property(CACHE OPENNMSMODEM_PULSE PROPERTY STRINGS AUTO ON OFF)

add_library(opennmsmodem_port_audio STATIC ${CMAKE_CURRENT_LIST_DIR}/port_audio_linux.c ${CMAKE_CURRENT_LIST_DIR}/../common/recorder_wav.c)
target_include_directories(opennmsmodem_port_audio PUBLIC ${CMAKE_CURRENT_LIST_DIR}/.. PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/../common)
target_link_libraries(opennmsmodem_port_audio PUBLIC modemcommon m)

if(OPENNMSMODEM_ALSA)
    find_package(ALSA REQUIRED)
    target_sources(opennmsmodem_port_audio PRIVATE ${CMAKE_CURRENT_LIST_DIR}/audio_alsa.c)
    target_compile_definitions(opennmsmodem_port_audio PRIVATE OPENNMSMODEM_HAVE_ALSA=1)
    target_link_libraries(opennmsmodem_port_audio PUBLIC ALSA::ALSA)
endif()
if(NOT OPENNMSMODEM_PULSE STREQUAL "OFF")
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(OPENNMSMODEM_LIBPULSE QUIET IMPORTED_TARGET libpulse)
    endif()
    if(OPENNMSMODEM_LIBPULSE_FOUND)
        target_sources(opennmsmodem_port_audio PRIVATE ${CMAKE_CURRENT_LIST_DIR}/audio_pulse.c)
        target_compile_definitions(opennmsmodem_port_audio PRIVATE OPENNMSMODEM_HAVE_PULSE=1)
        target_link_libraries(opennmsmodem_port_audio PUBLIC PkgConfig::OPENNMSMODEM_LIBPULSE)
        message(STATUS "opennmsmodem: PulseAudio / PipeWire backend enabled (libpulse ${OPENNMSMODEM_LIBPULSE_VERSION})")
        set(OPENNMSMODEM_PORT_AUDIO_CLI_CASES
            "pulse_without_radio|refusing PulseAudio playback to .xt_tx.: without --radio|--audio,pulse,--capture,xt_rx.monitor,--playback,xt_tx"
            "pulse_default_sink|refusing PulseAudio playback to .@DEFAULT_SINK@.: it routes to whatever the default device is|--audio,pulse,--capture,xt_rx.monitor,--playback,@DEFAULT_SINK@,--radio,--ptt,vox"
            PARENT_SCOPE)
    elseif(OPENNMSMODEM_PULSE STREQUAL "ON")
        message(FATAL_ERROR "OPENNMSMODEM_PULSE=ON: libpulse not found (install libpulse-dev)")
    else()
        message(STATUS "opennmsmodem: PulseAudio / PipeWire backend disabled (libpulse not found; install libpulse-dev)")
    endif()
endif()
