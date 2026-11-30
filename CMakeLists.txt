cmake_minimum_required(VERSION 3.13)
project(opennmsmodem VERSION 0.1.5 LANGUAGES C)

# opennmsmodem: VARA-compatible HF/FM modem written in C11 and tuned for the Raspberry Pi. Stand-alone it builds the opennmsmodem
# program with the sound-card interface (--iface audio). Added with add_subdirectory() by a parent project ), it provides the libraries and the opennmsmodem_cli_tests() function, and the parent builds the opennmsmodem
# program with its own interfaces.
#
# Copyright (c) 2026 opennms_group
# License: MIT License, see LICENSE.md.
# Origin: based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
# credited here out of respect for the original author.

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(OPENNMSMODEM_TOP ON)
else()
    set(OPENNMSMODEM_TOP OFF)
endif()

# The default ports are those of the system that builds the program.
if(WIN32)
    set(_opennmsmodem_default_port "windows")
else()
    set(_opennmsmodem_default_port "linux")
endif()
set(OPENNMSMODEM_AUDIO_PORT "${_opennmsmodem_default_port}" CACHE STRING "Audio port: the directory port/audio/<name> that provides the audio drivers (linux, windows, example)")
set_property(CACHE OPENNMSMODEM_AUDIO_PORT PROPERTY STRINGS linux windows example)
set(OPENNMSMODEM_SYSTEM_PORT "${_opennmsmodem_default_port}" CACHE STRING "System port: the directory port/system/<name> that provides the clocks, scheduling, signals, instance lock and files (linux, windows, example)")
set_property(CACHE OPENNMSMODEM_SYSTEM_PORT PROPERTY STRINGS linux windows example)
set(OPENNMSMODEM_SYSTEM_PORT_DIR "" CACHE PATH "Directory of a system port kept outside this tree (overrides OPENNMSMODEM_SYSTEM_PORT); it must define the target opennmsmodem_port_system")
set(OPENNMSMODEM_NETWORK_PORT "${_opennmsmodem_default_port}" CACHE STRING "Network port: the directory port/network/<name> that provides the network of the host servers (linux, windows, example)")
set_property(CACHE OPENNMSMODEM_NETWORK_PORT PROPERTY STRINGS linux windows example)
set(OPENNMSMODEM_NETWORK_PORT_DIR "" CACHE PATH "Directory of a network port kept outside this tree (overrides OPENNMSMODEM_NETWORK_PORT); it must define the target opennmsmodem_port_network")
set(OPENNMSMODEM_PTT_PORT "${_opennmsmodem_default_port}" CACHE STRING "PTT port: the directory port/ptt/<name> that provides the drivers that key the transmitter (linux, windows, example)")
set_property(CACHE OPENNMSMODEM_PTT_PORT PROPERTY STRINGS linux windows example)
set(OPENNMSMODEM_PTT_PORT_DIR "" CACHE PATH "Directory of a PTT port kept outside this tree (overrides OPENNMSMODEM_PTT_PORT); it must define the target opennmsmodem_port_ptt")
set(OPENNMSMODEM_AUDIO_PORT_DIR "" CACHE PATH "Directory of an audio port kept outside this tree (overrides OPENNMSMODEM_AUDIO_PORT); it must define the target opennmsmodem_port_audio")
option(OPENNMSMODEM_TESTS "Build the test programs" ON)
option(OPENNMSMODEM_NATIVE "Tune for the build machine (-mcpu=native / -march=native)" OFF)
option(OPENNMSMODEM_WERROR "Treat compiler warnings as errors (for CI)" OFF)
option(OPENNMSMODEM_PROGRAM "Build the stand-alone opennmsmodem program of opennmsmodem (sound-card interface only)" ${OPENNMSMODEM_TOP})
set(OPENNMSMODEM_SANITIZE "" CACHE STRING "Sanitizers, comma separated: address, undefined, thread, leak (e.g. address,undefined). 'thread' cannot be combined with address or leak")
set(OPENNMSMODEM_TURBO "auto" CACHE STRING "Turbo decoder kernel: auto (16-bit fixed point on ARM and x86 with SSE2, double elsewhere), fixed or float")
set_property(CACHE OPENNMSMODEM_TURBO PROPERTY STRINGS auto fixed float)
set(OPENNMSMODEM_OPT_LEVEL "-O3" CACHE STRING "Optimisation flags of the Release configuration (empty: use CMAKE_C_FLAGS only)")
option(OPENNMSMODEM_LTO "Link-time optimisation of the Release configuration of a stand-alone build (needs compiler support)" OFF)
option(OPENNMSMODEM_GC_SECTIONS "Place functions and data in their own sections and let the linker drop the unused ones" ON)
option(OPENNMSMODEM_REGISTERED "Enable the registered speeds (--registered, --offer-level)" OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_C_FLAGS_RELEASE "${OPENNMSMODEM_OPT_LEVEL}")
if(OPENNMSMODEM_TOP AND NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# Build flags of every opennmsmodem target, carried by an interface library so that a parent project compiles its own sources
# with the same flags. Reproducible floating point: no FMA contraction and plain complex arithmetic, so every platform
# evaluates the signal processing in the same order.
add_library(opennmsmodem_flags INTERFACE)
target_compile_options(opennmsmodem_flags INTERFACE -Wall -Wextra -ffp-contract=off -fcx-limited-range -fno-math-errno)
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    # Clang reports -fcx-limited-range as overriding its default complex-range setting; the override is intended.
    include(CheckCCompilerFlag)
    check_c_compiler_flag(-Wno-overriding-option OPENNMSMODEM_HAVE_WNO_OVERRIDING_OPTION)
    if(OPENNMSMODEM_HAVE_WNO_OVERRIDING_OPTION)
        target_compile_options(opennmsmodem_flags INTERFACE -Wno-overriding-option)
    endif()
endif()
target_compile_definitions(opennmsmodem_flags INTERFACE _GNU_SOURCE)
if(WIN32)
    # The oldest Windows the program must run on: 0x0601 is Windows 7, 0x0A00 Windows 10. The precise system clock (Windows 8) is
    # looked up at run time and the high-resolution timer (Windows 10 1803) is tried first, so a program built for 0x0601 uses them
    # where the system has them. The C99 printf conversions (%zu, %lld) are enabled on every MinGW runtime.
    set(OPENNMSMODEM_WINDOWS_MIN "0x0A00" CACHE STRING "Oldest Windows version the program supports, as a _WIN32_WINNT value (0x0601 Windows 7, 0x0A00 Windows 10)")
    target_compile_definitions(opennmsmodem_flags INTERFACE _WIN32_WINNT=${OPENNMSMODEM_WINDOWS_MIN} WINVER=${OPENNMSMODEM_WINDOWS_MIN} __USE_MINGW_ANSI_STDIO=1)
endif()
if(OPENNMSMODEM_WERROR)
    target_compile_options(opennmsmodem_flags INTERFACE -Werror)
endif()

if(OPENNMSMODEM_SANITIZE)
    string(REPLACE "," ";" _opennmsmodem_san_list "${OPENNMSMODEM_SANITIZE}")
    foreach(_s IN LISTS _opennmsmodem_san_list)
        if(NOT _s MATCHES "^(address|undefined|thread|leak)$")
            message(FATAL_ERROR "OPENNMSMODEM_SANITIZE: unknown sanitizer '${_s}' (use address, undefined, thread or leak)")
        endif()
    endforeach()
    if("thread" IN_LIST _opennmsmodem_san_list AND ("address" IN_LIST _opennmsmodem_san_list OR "leak" IN_LIST _opennmsmodem_san_list))
        message(FATAL_ERROR "OPENNMSMODEM_SANITIZE: thread cannot be combined with address or leak; use a separate build directory")
    endif()
    message(STATUS "Sanitizers: ${OPENNMSMODEM_SANITIZE}")
    # Frame pointers and debug info give readable reports; no recovery, so the first finding fails the run (and the CTest entry).
    target_compile_options(opennmsmodem_flags INTERFACE -fsanitize=${OPENNMSMODEM_SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer -g)
    target_link_options(opennmsmodem_flags INTERFACE -fsanitize=${OPENNMSMODEM_SANITIZE})
endif()

if(OPENNMSMODEM_GC_SECTIONS AND NOT MSVC AND NOT APPLE)
    target_compile_options(opennmsmodem_flags INTERFACE -ffunction-sections -fdata-sections)
    target_link_options(opennmsmodem_flags INTERFACE -Wl,--gc-sections)
endif()

# Link-time optimisation lets the compiler inline across the libraries (quantise, norm, powi, the FFT plan lookups). The
# floating-point flags above keep the arithmetic identical. A parent project decides about its own link step.
if(OPENNMSMODEM_LTO AND OPENNMSMODEM_TOP AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _opennmsmodem_ipo OUTPUT _opennmsmodem_ipo_msg LANGUAGES C)
    if(_opennmsmodem_ipo)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
        message(STATUS "opennmsmodem: link-time optimisation: on")
    else()
        message(STATUS "opennmsmodem: link-time optimisation: off (${_opennmsmodem_ipo_msg})")
    endif()
endif()

if(OPENNMSMODEM_NATIVE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm|aarch64")
        target_compile_options(opennmsmodem_flags INTERFACE -mcpu=native)
    else()
        target_compile_options(opennmsmodem_flags INTERFACE -march=native)
    endif()
endif()

if(OPENNMSMODEM_TURBO STREQUAL "fixed")
    target_compile_definitions(opennmsmodem_flags INTERFACE OPENNMSMODEM_TURBO_FORCE_FIXED=1)
elseif(OPENNMSMODEM_TURBO STREQUAL "float")
    target_compile_definitions(opennmsmodem_flags INTERFACE OPENNMSMODEM_TURBO_FORCE_FLOAT=1)
elseif(NOT OPENNMSMODEM_TURBO STREQUAL "auto")
    message(FATAL_ERROR "OPENNMSMODEM_TURBO must be auto, fixed or float")
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

set(OPENNMSMODEM_DIR ${CMAKE_CURRENT_SOURCE_DIR})

# Modems that are built: USE_MODEM_HF and USE_MODEM_FM, each 0 or 1.
# The values come from mainmodem/mainmodem_config.h; a -DUSE_MODEM_...=0|1 on the command line (or set by a parent project)
# takes precedence. Any non-empty subset can be built. The values reach every target as compile definitions, so the sources
# of a modem that is not selected are left out of the libraries and of the program.
set(OPENNMSMODEM_CONFIG_HEADER ${OPENNMSMODEM_DIR}/mainmodem/mainmodem_config.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${OPENNMSMODEM_CONFIG_HEADER})
file(STRINGS ${OPENNMSMODEM_CONFIG_HEADER} _opennmsmodem_cfg_lines REGEX "^#define[ \t]+USE_(MODEM_)?[A-Z_]+[ \t]+[01]")
# USE_GUI: 1 builds the functions that serve an external GUI, 0 builds a stand-alone service without them.
if(NOT DEFINED USE_GUI)
    set(USE_GUI 1)
    foreach(_line IN LISTS _opennmsmodem_cfg_lines)
        if(_line MATCHES "^#define[ \t]+USE_GUI[ \t]+([01])")
            set(USE_GUI ${CMAKE_MATCH_1})
        endif()
    endforeach()
endif()
if(USE_GUI)
    set(USE_GUI 1)
    message(STATUS "opennmsmodem: GUI support: on (USE_GUI=1)")
else()
    set(USE_GUI 0)
    message(STATUS "opennmsmodem: GUI support: off (USE_GUI=0), stand-alone service")
endif()
foreach(_opt HF FM)
    if(NOT DEFINED USE_MODEM_${_opt})
        set(USE_MODEM_${_opt} 0)
        foreach(_line IN LISTS _opennmsmodem_cfg_lines)
            if(_line MATCHES "^#define[ \t]+USE_MODEM_${_opt}[ \t]+([01])")
                set(USE_MODEM_${_opt} ${CMAKE_MATCH_1})
            endif()
        endforeach()
    endif()
    if(USE_MODEM_${_opt})
        set(USE_MODEM_${_opt} 1)
        set(OPENNMSMODEM_HAVE_${_opt} ON)
    else()
        set(USE_MODEM_${_opt} 0)
        set(OPENNMSMODEM_HAVE_${_opt} OFF)
    endif()
endforeach()
if(NOT OPENNMSMODEM_HAVE_HF AND NOT OPENNMSMODEM_HAVE_FM)
    message(FATAL_ERROR "At least one of USE_MODEM_HF and USE_MODEM_FM must be 1")
endif()
set(OPENNMSMODEM_FEATURES "")
foreach(_opt HF FM)
    if(USE_MODEM_${_opt})
        string(TOLOWER "${_opt}" _name)
        list(APPEND OPENNMSMODEM_FEATURES ${_name})
    endif()
endforeach()
string(REPLACE ";" "," OPENNMSMODEM_FEATURES_TEXT "${OPENNMSMODEM_FEATURES}")
message(STATUS "opennmsmodem: modems built: ${OPENNMSMODEM_FEATURES_TEXT}")
target_compile_definitions(opennmsmodem_flags INTERFACE USE_MODEM_HF=${USE_MODEM_HF} USE_MODEM_FM=${USE_MODEM_FM} USE_GUI=${USE_GUI})

# The modem is split into four libraries and the program that uses them. The libraries never call the C library allocator:
# every block they need is requested through the opennmsmodem_allocator that the program installs (see mainmodem/mem.c), so the
# program creates and owns all dynamic memory. The libraries are linked in a strict hierarchy (modemhf, modemfm and
# modemnetwork see modemcommon only), which the include paths enforce.
#
#   modemcommon   libmodemcommon: primitives shared by both modems (DSP, FEC, turbo codes, ARQ core, AX.25, record table helpers).
#   modemhf       libmodemhf: everything specific to the VARA HF modem (PSK / FSK / OFDM transmitter and receiver, ARQ session).
#   modemfm       libmodemfm: everything specific to the VARA FM modem (OFDM transmitter and receiver, ARQ session).
#   modemnetwork  libmodemnetwork: the host interface (command parser, TCP command / data servers, KISS server), without any
#                 network or thread of its own: it reaches the network through the network port.
#   port/system   the system port (opennmsmodem_port_system): clocks, scheduling, signals, instance lock, files, release helper.
#   port/network  the network port (opennmsmodem_port_network): the platform side of the network, one directory per platform.
#   mainmodem     the program: station, TNC, audio driver selection, logging, memory provider and command line.
#   port/ptt      the PTT port (opennmsmodem_port_ptt): the drivers that key the transmitter, one directory per platform.
#   port/audio    the audio port (opennmsmodem_port_audio): the platform side of the audio, one directory per platform.

# Shared physical layer, coding and ARQ core: only what both modems (or the host interface) use.
file(GLOB OPENNMSMODEM_COMMON_SRC CONFIGURE_DEPENDS ${OPENNMSMODEM_DIR}/src/libmodemcommon/*.c)
# System port: clocks, scheduling, signals, the single-instance lock, safe file opening and the release helper. The contract is
# port/system/opennmsmodem_port_system.h; the port directory defines the target opennmsmodem_port_system.
if(OPENNMSMODEM_SYSTEM_PORT_DIR)
    add_subdirectory(${OPENNMSMODEM_SYSTEM_PORT_DIR} ${CMAKE_CURRENT_BINARY_DIR}/port_system)
elseif(EXISTS ${OPENNMSMODEM_DIR}/port/system/${OPENNMSMODEM_SYSTEM_PORT}/CMakeLists.txt)
    add_subdirectory(${OPENNMSMODEM_DIR}/port/system/${OPENNMSMODEM_SYSTEM_PORT} ${CMAKE_CURRENT_BINARY_DIR}/port_system)
else()
    message(FATAL_ERROR "OPENNMSMODEM_SYSTEM_PORT=${OPENNMSMODEM_SYSTEM_PORT}: there is no port/system/${OPENNMSMODEM_SYSTEM_PORT}")
endif()
if(NOT TARGET opennmsmodem_port_system)
    message(FATAL_ERROR "the system port does not define the target opennmsmodem_port_system")
endif()

add_library(modemcommon STATIC ${OPENNMSMODEM_COMMON_SRC})
target_include_directories(modemcommon PUBLIC ${OPENNMSMODEM_DIR}/src/libmodemcommon)
target_link_libraries(modemcommon PUBLIC opennmsmodem_flags Threads::Threads m ZLIB::ZLIB opennmsmodem_port_system)

# VARA HF modem (built only when USE_MODEM_HF is 1).
set(OPENNMSMODEM_LIB_TARGETS modemcommon)
if(OPENNMSMODEM_HAVE_HF)
    file(GLOB OPENNMSMODEM_HF_SRC CONFIGURE_DEPENDS ${OPENNMSMODEM_DIR}/src/libmodemhf/*.c)
    add_library(modemhf STATIC ${OPENNMSMODEM_HF_SRC})
    target_include_directories(modemhf PUBLIC ${OPENNMSMODEM_DIR}/src/libmodemhf)
    target_link_libraries(modemhf PUBLIC modemcommon)
    list(APPEND OPENNMSMODEM_LIB_TARGETS modemhf)
endif()

# VARA FM modem (built only when USE_MODEM_FM is 1).
if(OPENNMSMODEM_HAVE_FM)
    file(GLOB OPENNMSMODEM_FM_SRC CONFIGURE_DEPENDS ${OPENNMSMODEM_DIR}/src/libmodemfm/*.c)
    add_library(modemfm STATIC ${OPENNMSMODEM_FM_SRC})
    target_include_directories(modemfm PUBLIC ${OPENNMSMODEM_DIR}/src/libmodemfm)
    target_link_libraries(modemfm PUBLIC modemcommon)
    list(APPEND OPENNMSMODEM_LIB_TARGETS modemfm)
endif()

# Network port: everything the host servers need from the platform (listening, accepting, reading and writing TCP clients).
# The contract is port/network/opennmsmodem_port_network.h; the port directory defines the target opennmsmodem_port_network.
if(OPENNMSMODEM_NETWORK_PORT_DIR)
    add_subdirectory(${OPENNMSMODEM_NETWORK_PORT_DIR} ${CMAKE_CURRENT_BINARY_DIR}/port_network)
elseif(EXISTS ${OPENNMSMODEM_DIR}/port/network/${OPENNMSMODEM_NETWORK_PORT}/CMakeLists.txt)
    add_subdirectory(${OPENNMSMODEM_DIR}/port/network/${OPENNMSMODEM_NETWORK_PORT} ${CMAKE_CURRENT_BINARY_DIR}/port_network)
else()
    message(FATAL_ERROR "OPENNMSMODEM_NETWORK_PORT=${OPENNMSMODEM_NETWORK_PORT}: there is no port/network/${OPENNMSMODEM_NETWORK_PORT}")
endif()
if(NOT TARGET opennmsmodem_port_network)
    message(FATAL_ERROR "the network port does not define the target opennmsmodem_port_network")
endif()

# Host interface: command parser, TCP command / data servers, KISS server.
file(GLOB OPENNMSMODEM_NETWORK_SRC CONFIGURE_DEPENDS ${OPENNMSMODEM_DIR}/src/libmodemnetwork/*.c)
add_library(modemnetwork STATIC ${OPENNMSMODEM_NETWORK_SRC})
target_include_directories(modemnetwork PUBLIC ${OPENNMSMODEM_DIR}/src/libmodemnetwork)
target_link_libraries(modemnetwork PUBLIC modemcommon opennmsmodem_port_network)
list(APPEND OPENNMSMODEM_LIB_TARGETS modemnetwork)

# mainmodem: memory provider, station, TNC, logging, audio driver selection, the release helper, the sound-card interface and the
# program (opennmsmodem_app_main). opennmsmodem_app is kept as an alias for programs that build on the former target name.
set(OPENNMSMODEM_APP_SRC ${OPENNMSMODEM_DIR}/mainmodem/app.c ${OPENNMSMODEM_DIR}/mainmodem/audio.c ${OPENNMSMODEM_DIR}/mainmodem/busy.c
                 ${OPENNMSMODEM_DIR}/mainmodem/cwid.c ${OPENNMSMODEM_DIR}/mainmodem/features.c ${OPENNMSMODEM_DIR}/mainmodem/iface_audio.c
                 ${OPENNMSMODEM_DIR}/mainmodem/log.c ${OPENNMSMODEM_DIR}/mainmodem/mem.c ${OPENNMSMODEM_DIR}/mainmodem/ptt.c
                 ${OPENNMSMODEM_DIR}/mainmodem/runtime.c ${OPENNMSMODEM_DIR}/mainmodem/station.c ${OPENNMSMODEM_DIR}/mainmodem/tnc.c)
add_library(mainmodem STATIC ${OPENNMSMODEM_APP_SRC})
add_library(opennmsmodem_app ALIAS mainmodem)
target_include_directories(mainmodem PUBLIC ${OPENNMSMODEM_DIR}/mainmodem)
target_link_libraries(mainmodem PUBLIC ${OPENNMSMODEM_LIB_TARGETS})
target_compile_definitions(mainmodem PRIVATE OPENNMSMODEM_VERSION="${PROJECT_VERSION}")
if(OPENNMSMODEM_REGISTERED)
    target_compile_definitions(mainmodem PRIVATE OPENNMSMODEM_HAVE_REGISTERED=1)
endif()

# PTT port: the hardware drivers that key the transmitter (serial lines, GPIO, USB sound chips, rig control). The contract is
# port/ptt/opennmsmodem_port_ptt.h; the port directory defines the target opennmsmodem_port_ptt.
if(OPENNMSMODEM_PTT_PORT_DIR)
    add_subdirectory(${OPENNMSMODEM_PTT_PORT_DIR} ${CMAKE_CURRENT_BINARY_DIR}/port_ptt)
elseif(EXISTS ${OPENNMSMODEM_DIR}/port/ptt/${OPENNMSMODEM_PTT_PORT}/CMakeLists.txt)
    add_subdirectory(${OPENNMSMODEM_DIR}/port/ptt/${OPENNMSMODEM_PTT_PORT} ${CMAKE_CURRENT_BINARY_DIR}/port_ptt)
else()
    message(FATAL_ERROR "OPENNMSMODEM_PTT_PORT=${OPENNMSMODEM_PTT_PORT}: there is no port/ptt/${OPENNMSMODEM_PTT_PORT}")
endif()
if(NOT TARGET opennmsmodem_port_ptt)
    message(FATAL_ERROR "the PTT port does not define the target opennmsmodem_port_ptt")
endif()
target_link_libraries(mainmodem PUBLIC opennmsmodem_port_ptt)

# Audio port: everything that depends on the platform (sound API, clock, capture file). The contract is
# port/audio/opennmsmodem_port_audio.h; the port directory defines the target opennmsmodem_port_audio and may set
# OPENNMSMODEM_PORT_AUDIO_CLI_CASES (command-line checks of its drivers).
if(OPENNMSMODEM_AUDIO_PORT_DIR)
    add_subdirectory(${OPENNMSMODEM_AUDIO_PORT_DIR} ${CMAKE_CURRENT_BINARY_DIR}/port_audio)
elseif(EXISTS ${OPENNMSMODEM_DIR}/port/audio/${OPENNMSMODEM_AUDIO_PORT}/CMakeLists.txt)
    add_subdirectory(${OPENNMSMODEM_DIR}/port/audio/${OPENNMSMODEM_AUDIO_PORT} ${CMAKE_CURRENT_BINARY_DIR}/port_audio)
else()
    message(FATAL_ERROR "OPENNMSMODEM_AUDIO_PORT=${OPENNMSMODEM_AUDIO_PORT}: there is no port/audio/${OPENNMSMODEM_AUDIO_PORT}")
endif()
if(NOT TARGET opennmsmodem_port_audio)
    message(FATAL_ERROR "the audio port does not define the target opennmsmodem_port_audio")
endif()
target_link_libraries(mainmodem PUBLIC opennmsmodem_port_audio)

# Command-line checks of a opennmsmodem executable: each invocation must be refused with the given message.
# Cases are "name|expected message|arguments separated by commas".
set(OPENNMSMODEM_CLI_CASES "drive_low|--drive-db must be|--drive-db,-31" "ptt_without_radio|--ptt needs --radio|--ptt,vox"
                     "unknown_iface|--iface \"none\": expected|--iface,none" "radio_without_vox|needs --ptt vox|--iface,audio,--radio"
                     "null_audio_radio|--audio null cannot transmit|--radio,--ptt,vox"
                     "ptt_unknown|--ptt serial: expected vox or mock|--radio,--ptt,serial"
                     "ptt_mock_without_radio|--ptt needs --radio|--ptt,mock"
                     "ptt_mock_null_audio|--audio null cannot transmit|--radio,--ptt,mock"
                     "emulate_version_unknown|--emulate-version 4.3.9: expected a version A.B.C from 4.|--emulate-version,4.3.9"
                     "remote_addr_refused|is not a loopback address: refusing|--addr,0.0.0.0")
# Options that the build leaves out must be refused by name, and the build report must list what is built.
if(NOT OPENNMSMODEM_HAVE_HF)
    list(APPEND OPENNMSMODEM_CLI_CASES "hf_not_built|the VARA HF modem is not built|--hf,2300")
endif()
if(NOT OPENNMSMODEM_HAVE_FM)
    list(APPEND OPENNMSMODEM_CLI_CASES "fm_not_built|the VARA FM modem is not built|--fm,wide")
endif()
if(OPENNMSMODEM_PORT_AUDIO_CLI_CASES)
    list(APPEND OPENNMSMODEM_CLI_CASES ${OPENNMSMODEM_PORT_AUDIO_CLI_CASES})
endif()
if(NOT OPENNMSMODEM_TOP)
    set(OPENNMSMODEM_CLI_CASES ${OPENNMSMODEM_CLI_CASES} PARENT_SCOPE)
endif()

function(opennmsmodem_cli_tests exe)
    foreach(_case IN LISTS ARGN)
        string(REPLACE "," ";" _case "${_case}")
        string(REPLACE "|" ";" _parts "${_case}")
        list(GET _parts 0 _name)
        list(GET _parts 1 _regex)
        list(SUBLIST _parts 2 -1 _extra)
        add_test(NAME cli_${_name} COMMAND ${exe} --config /dev/null --call TEST1 --audio null ${_extra})
        set_tests_properties(cli_${_name} PROPERTIES PASS_REGULAR_EXPRESSION "${_regex}")
    endforeach()
endfunction()

if(OPENNMSMODEM_PROGRAM)
    add_executable(opennmsmodem ${OPENNMSMODEM_DIR}/mainmodem/main.c)
    target_link_libraries(opennmsmodem PRIVATE mainmodem)
    install(TARGETS opennmsmodem RUNTIME DESTINATION bin)
endif()

if(OPENNMSMODEM_TESTS)
    if(OPENNMSMODEM_TOP)
        enable_testing()
    endif()
    set(OPENNMSMODEM_PEER "" CACHE FILEPATH "Peer program for the t_interop interoperability test (needs tests/t_interop.c)")
    set(OPENNMSMODEM_REF_DUMPS "" CACHE PATH "Directory of reference transmit dumps (adds the t_tx test, needs tests/t_tx.c)")
    # These tests use POSIX calls (setenv, symlink, getrusage, sockets) and are built for POSIX systems only.
    set(_opennmsmodem_posix_tests t_link t_host t_ptt)
    foreach(t t_tables t_tx t_turbo t_hfrx t_fmrx t_link t_interop t_host t_dsp t_ax25 t_ptt t_audio)
        if(WIN32 AND t IN_LIST _opennmsmodem_posix_tests)
            continue()
        endif()
        if(EXISTS ${OPENNMSMODEM_DIR}/tests/${t}.c)
            add_executable(${t} ${OPENNMSMODEM_DIR}/tests/${t}.c)
            target_link_libraries(${t} PRIVATE mainmodem)
        else()
            message(STATUS "Test ${t} skipped: tests/${t}.c is not present")
        endif()
    endforeach()
    if(OPENNMSMODEM_SYSTEM_PORT STREQUAL "example" AND NOT OPENNMSMODEM_SYSTEM_PORT_DIR AND TARGET t_ptt)
        target_compile_definitions(t_ptt PRIVATE OPENNMSMODEM_TEST_SYSTEM_EXAMPLE=1)
    endif()
    # The tests that exercise a modem exist only when that modem is built; each test reports the build it ran against.
    set(_opennmsmodem_tests t_tables t_turbo t_link t_dsp t_ax25 t_ptt t_audio)
    # t_host talks to the servers through real sockets: it runs with the Linux network port. The in-memory network of the
    # example port is exercised by t_net_example.
    if(OPENNMSMODEM_HAVE_HF AND OPENNMSMODEM_NETWORK_PORT STREQUAL "linux" AND NOT OPENNMSMODEM_NETWORK_PORT_DIR)
        list(APPEND _opennmsmodem_tests t_host)
    endif()
    # t_ptt_port exercises the drivers of the PTT port: the Linux port against a FIFO, a TCP server and a pseudo-terminal, the
    # example port against its register. The drivers of another port are not known to the test, which then checks the table only.
    if(NOT WIN32 AND EXISTS ${OPENNMSMODEM_DIR}/tests/t_ptt_port.c)
        add_executable(t_ptt_port ${OPENNMSMODEM_DIR}/tests/t_ptt_port.c)
        target_link_libraries(t_ptt_port PRIVATE mainmodem)
        if(OPENNMSMODEM_PTT_PORT STREQUAL "linux" AND NOT OPENNMSMODEM_PTT_PORT_DIR)
            target_compile_definitions(t_ptt_port PRIVATE OPENNMSMODEM_TEST_PTT_LINUX=1)
        elseif(OPENNMSMODEM_PTT_PORT STREQUAL "example" AND NOT OPENNMSMODEM_PTT_PORT_DIR)
            target_compile_definitions(t_ptt_port PRIVATE OPENNMSMODEM_TEST_PTT_EXAMPLE=1)
        endif()
        list(APPEND _opennmsmodem_tests t_ptt_port)
    endif()
    # t_release forks real processes to check the release helper: it runs with the Linux system port.
    if(OPENNMSMODEM_SYSTEM_PORT STREQUAL "linux" AND NOT OPENNMSMODEM_SYSTEM_PORT_DIR AND EXISTS ${OPENNMSMODEM_DIR}/tests/t_release.c)
        add_executable(t_release ${OPENNMSMODEM_DIR}/tests/t_release.c)
        target_link_libraries(t_release PRIVATE mainmodem)
        list(APPEND _opennmsmodem_tests t_release)
    endif()
    if(OPENNMSMODEM_NETWORK_PORT STREQUAL "example" AND NOT OPENNMSMODEM_NETWORK_PORT_DIR)
        add_executable(t_net_example ${OPENNMSMODEM_DIR}/tests/t_net_example.c)
        target_link_libraries(t_net_example PRIVATE mainmodem)
        list(APPEND _opennmsmodem_tests t_net_example)
    endif()
    foreach(t IN LISTS _opennmsmodem_tests)
        if(TARGET ${t})
            add_test(NAME ${t} COMMAND ${t})
        endif()
    endforeach()
    # chansim is the channel simulator of the interoperability bench (tests/tools/chansim.c); its self-test needs Python.
    if(NOT WIN32 AND EXISTS ${OPENNMSMODEM_DIR}/tests/tools/chansim.c)
        add_executable(chansim ${OPENNMSMODEM_DIR}/tests/tools/chansim.c)
        target_link_libraries(chansim PRIVATE m)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME chansim COMMAND ${Python3_EXECUTABLE} -I ${OPENNMSMODEM_DIR}/tests/interop/selftest_chansim.py $<TARGET_FILE:chansim>)
        endif()
    endif()
    # The libraries stay separated by functionality: the common library holds only what both modems use, and no library includes
    # a header of a sibling mode (tests/check_separation.py).
    if(EXISTS ${OPENNMSMODEM_DIR}/tests/check_separation.py)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME libs_separation COMMAND ${Python3_EXECUTABLE} -I ${OPENNMSMODEM_DIR}/tests/check_separation.py ${OPENNMSMODEM_DIR})
        endif()
    endif()
    # The libraries must not call the C library allocator (they use the allocator installed by the program).
    if(CMAKE_NM)
        set(_opennmsmodem_lib_files "")
        foreach(_lib IN LISTS OPENNMSMODEM_LIB_TARGETS)
            list(APPEND _opennmsmodem_lib_files "$<TARGET_FILE:${_lib}>")
        endforeach()
        add_test(NAME libs_no_alloc COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} "-DLIBS=${_opennmsmodem_lib_files}"
                 -P ${OPENNMSMODEM_DIR}/cmake/check_no_alloc.cmake)
    endif()
    # The command-line checks pass /dev/null as the configuration file and use shell-created links: they run on POSIX systems.
    if(OPENNMSMODEM_PROGRAM AND NOT WIN32)
        opennmsmodem_cli_tests(opennmsmodem ${OPENNMSMODEM_CLI_CASES})
        # The command port against VARA HF 4.9.0's recorded replies (tests/vectors/vara_hf_host); needs Python 3.
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND AND OPENNMSMODEM_HAVE_HF)
            add_test(NAME host_conformance COMMAND ${Python3_EXECUTABLE} -I ${OPENNMSMODEM_DIR}/tests/host_conformance.py
                                                   $<TARGET_FILE:opennmsmodem> ${OPENNMSMODEM_DIR}/tests/vectors/vara_hf_host)
            set_tests_properties(host_conformance PROPERTIES TIMEOUT 400)
        endif()
        add_test(NAME cli_features COMMAND opennmsmodem --features)
        set_tests_properties(cli_features PROPERTIES PASS_REGULAR_EXPRESSION "features: ${OPENNMSMODEM_FEATURES_TEXT}")
        # --log and --record must refuse a symbolic link, here one whose target does not exist (so nothing may be created). The
        # example system port cannot refuse a link.
        if(NOT (OPENNMSMODEM_SYSTEM_PORT STREQUAL "example" AND NOT OPENNMSMODEM_SYSTEM_PORT_DIR))
            set(_link_target ${CMAKE_CURRENT_BINARY_DIR}/cli_symlink_target)
            foreach(_kind log record)
                set(_link ${CMAKE_CURRENT_BINARY_DIR}/cli_${_kind}_link)
                if(_kind STREQUAL "record")
                    set(_link ${_link}.wav)
                endif()
                file(REMOVE ${_link} ${_link_target})
                execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink ${_link_target} ${_link})
            endforeach()
            add_test(NAME cli_log_symlink COMMAND opennmsmodem --config /dev/null --call TEST1 --audio null --log ${CMAKE_CURRENT_BINARY_DIR}/cli_log_link)
            set_tests_properties(cli_log_symlink PROPERTIES PASS_REGULAR_EXPRESSION "--log .*symbolic links are refused")
            add_test(NAME cli_record_symlink COMMAND opennmsmodem --config /dev/null --call TEST1 --audio null --record ${CMAKE_CURRENT_BINARY_DIR}/cli_record_link.wav)
            set_tests_properties(cli_record_symlink PROPERTIES PASS_REGULAR_EXPRESSION "--record .*symbolic links are refused")
        endif()
    endif()
    if(OPENNMSMODEM_REF_DUMPS AND TARGET t_tx)
        add_test(NAME t_tx COMMAND t_tx ${OPENNMSMODEM_REF_DUMPS})
    endif()
    if(OPENNMSMODEM_PEER AND TARGET t_interop)
        set(_opennmsmodem_peer_modes "")
        if(OPENNMSMODEM_HAVE_HF)
            list(APPEND _opennmsmodem_peer_modes "hf;0" "hf;1" "hf;2")
        endif()
        if(OPENNMSMODEM_HAVE_FM)
            list(APPEND _opennmsmodem_peer_modes "fm;0" "fm;1")
        endif()
        foreach(m IN LISTS _opennmsmodem_peer_modes)
            foreach(r call answer)
                string(REPLACE ";" "_" n "${m}")
                add_test(NAME t_interop_${n}_${r} COMMAND t_interop ${OPENNMSMODEM_PEER} ${m} ${r} 3000)
            endforeach()
        endforeach()
    endif()
endif()
