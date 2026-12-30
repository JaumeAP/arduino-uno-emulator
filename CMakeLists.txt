# The library uno_emulator and the program run-uno. simavr is downloaded at the
# version below and only the ATmega328P of it is compiled, so nothing has to be
# installed for it.
cmake_minimum_required(VERSION 3.19)
project(arduino_uno_emulator LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The avr-gcc headers that describe the chip.
find_path(AVR_INCLUDE avr/iom328p.h
    PATHS "$ENV{HOME}/.platformio/packages/toolchain-atmelavr/avr/include" /usr/lib/avr/include
    NO_DEFAULT_PATH DOC "Include folder of avr-gcc's C library")
if(NOT AVR_INCLUDE)
    message(FATAL_ERROR "avr/iom328p.h not found: install PlatformIO's atmelavr platform or avr-libc, "
        "or give its folder with -DAVR_INCLUDE=")
endif()

include(FetchContent)
# A patch that changes has to be applied again, and simavr compiled again.
file(GLOB patches CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patches/simavr-*.patch)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${patches})
set(patches_hash "")
foreach(patch ${patches})
    file(SHA256 ${patch} hash)
    string(APPEND patches_hash ${hash})
endforeach()
string(SHA256 patches_hash "${patches_hash}")
FetchContent_Declare(simavr
    GIT_REPOSITORY https://github.com/buserror/simavr.git
    GIT_TAG f44723e8c42431136d5b4de81f789ded56d7e8fa # v1.8
    # What it does differently from the chip.
    PATCH_COMMAND ${CMAKE_COMMAND} -DPATCHES=${CMAKE_CURRENT_LIST_DIR}/patches -DHASH=${patches_hash}
        -P ${CMAKE_CURRENT_LIST_DIR}/cmake/PatchSimavr.cmake
    SOURCE_SUBDIR none) # it has no CMake of its own
FetchContent_MakeAvailable(simavr)

set(sim ${simavr_SOURCE_DIR}/simavr/sim)
set(cores ${simavr_SOURCE_DIR}/simavr/cores)
file(GLOB simavr_sources ${sim}/avr_*.c ${sim}/sim_*.c)
list(REMOVE_ITEM simavr_sources
    ${sim}/sim_dwarf.c # debug information, needs libdwarf
    ${sim}/avr_spi.c ${sim}/avr_timer.c ${sim}/avr_twi.c
    ${sim}/avr_uart.c) # src/Uno*.cpp take their place

# What simavr's Makefile generates: the list of the chips that are compiled.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/config/sim_core_config.h
"#pragma once
#define CONFIG_SIMAVR_VERSION \"1.8\"
#define CONFIG_MEGA328 1
")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/config/sim_core_decl.h
"#pragma once
#include \"sim_core_config.h\"
extern avr_kind_t mega328;
extern avr_kind_t * avr_kind[];
#ifdef AVR_KIND_DECL
avr_kind_t * avr_kind[] = { &mega328, NULL };
#endif
")

add_library(simavr STATIC ${simavr_sources} ${cores}/sim_mega328.c ${cores}/sim_megax8.c
    src/UnoParts.cpp src/UnoSpi.cpp src/UnoTimers.cpp src/UnoTwi.cpp src/UnoUart.cpp)
set_target_properties(simavr PROPERTIES C_STANDARD 99)
target_compile_features(simavr PUBLIC cxx_std_17)
target_include_directories(simavr SYSTEM PUBLIC ${sim} ${CMAKE_CURRENT_BINARY_DIR}/config)
target_compile_options(simavr PRIVATE $<IF:$<COMPILE_LANGUAGE:CXX>,-Wall,-w>)
# After every other folder: the chip's headers, and not the C library's.
target_compile_options(simavr PRIVATE "$<$<COMPILE_LANGUAGE:C>:SHELL:-idirafter \"${AVR_INCLUDE}\">")

add_library(uno_emulator STATIC src/UnoEmulator.cpp src/HexFile.cpp src/SimavrStep.cpp src/UnoRegisters.cpp src/UnoSystem.cpp src/UnoAdcTriggers.cpp
    src/UnoBuses.cpp
    src/UnoClocks.cpp src/UnoEvents.cpp src/UnoInterrupts.cpp
    src/UnoMeasurements.cpp src/UnoPins.cpp src/UnoSerial.cpp src/UnoSleep.cpp)
target_compile_features(uno_emulator PUBLIC cxx_std_17)
target_include_directories(uno_emulator PUBLIC src)
target_compile_options(uno_emulator PRIVATE -Wall -Wextra)
target_link_libraries(uno_emulator PUBLIC simavr)

add_executable(run-uno src/run-uno.cpp)
target_compile_options(run-uno PRIVATE -Wall -Wextra)
target_link_libraries(run-uno PRIVATE uno_emulator)

# The test needs PlatformIO, to compile its sketch.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
    add_executable(uno_test tests/uno_test.cpp)
    target_compile_options(uno_test PRIVATE -Wall -Wextra)
    target_link_libraries(uno_test PRIVATE uno_emulator)
    add_test(NAME sketch COMMAND pio run -s -d ${CMAKE_CURRENT_SOURCE_DIR}/tests/sketch)
    # The core that compiles the sketch brings the bootloader too.
    set(platformio $ENV{PLATFORMIO_CORE_DIR})
    if(NOT platformio)
        set(platformio $ENV{HOME}/.platformio)
    endif()
    add_test(NAME uno COMMAND uno_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/sketch/.pio/build/uno/firmware.hex
        ${platformio}/packages/framework-arduino-avr/bootloaders/optiboot/optiboot_atmega328.hex)
    set_tests_properties(sketch PROPERTIES FIXTURES_SETUP sketch)
    set_tests_properties(uno PROPERTIES FIXTURES_REQUIRED sketch TIMEOUT 60)

    # The emulator against what a real UNO does: docs/fidelity-audit.md.
    add_executable(registers_test tests/registers_test.cpp)
    target_compile_options(registers_test PRIVATE -Wall -Wextra)
    target_link_libraries(registers_test PRIVATE uno_emulator)
    add_test(NAME registers COMMAND registers_test)
    add_executable(conformance_test tests/conformance_test.cpp)
    target_compile_options(conformance_test PRIVATE -Wall -Wextra)
    target_link_libraries(conformance_test PRIVATE uno_emulator)
    add_test(NAME conformance_sketch COMMAND pio run -s -d ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance)
    add_test(NAME conformance
        COMMAND conformance_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/.pio/build/uno/firmware.hex)
    set_tests_properties(conformance_sketch PROPERTIES FIXTURES_SETUP conformance)
    set_tests_properties(conformance PROPERTIES FIXTURES_REQUIRED conformance TIMEOUT 120)
endif()
