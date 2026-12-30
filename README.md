# arduino-uno-emulator

Runs a compiled Arduino UNO R3 program, the real `.hex` file, on a computer,
on a simulated ATmega328P ([simavr](https://github.com/buserror/simavr)). Any
sketch: what is wired to the board is up to you. No board is needed.

## Run a program

It needs git, a C and C++ compiler, CMake 3.19 or later, and the AVR headers
of PlatformIO's `atmelavr` platform or of avr-libc.

```sh
cmake -S . -B build && cmake --build build
build/run-uno .pio/build/uno/firmware.hex --seconds 5 --low 4 --analog 0 2.5
```

The first build downloads simavr at a fixed version and corrects it with the files in `patches/`;
`tools/make-patches.sh` writes them again after an edit.
`run-uno` with no arguments lists the other options, such as the EEPROM and the bootloader.

## Write a test

`src/UnoEmulator.h` is the whole interface: pins, analog inputs, the serial
port both ways, SPI and I2C devices, events at a given time, the reset button, the supply, the EEPROM,
the bootloader, restarts, faults and measurements of RAM and of the time with
interrupts off.

```cmake
include(FetchContent)
FetchContent_Declare(uno_emulator
    GIT_REPOSITORY https://github.com/JaumeAP/arduino-uno-emulator.git
    GIT_TAG <commit>)
FetchContent_MakeAvailable(uno_emulator)
target_link_libraries(my_test PRIVATE uno_emulator)
```

```cpp
UnoEmulator board("firmware.hex");
board.onSerial([](uint8_t byte) { putchar(byte); });
board.at(1.0, [&](double) { board.setPin(2, true); return -1; });
board.runUntil(2.0);
```

## Test the emulator

With PlatformIO too:

```sh
cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

CI runs it on Linux and macOS.
How close the emulator is to a real UNO, and what is missing:
`docs/fidelity-audit.md`.

## Not there

Electrical behaviour, the USB chip and other boards. `chip()`
gives simavr's own interface for what the class does not wrap.

## Licence

Copyright (C) 2026 Jaume Puig. GNU General Public License, version 3 or
later: see `LICENSE`. simavr, which is downloaded and linked, has the same one.
