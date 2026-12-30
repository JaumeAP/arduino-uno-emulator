# Architecture: arduino-uno-emulator

## Purpose

Runs a compiled Arduino UNO R3 `.hex` program on a computer, on a simulated
ATmega328P, so that it can be run and tested without a board (`README.md`).

## Context

```mermaid
flowchart LR
    user[Person at a shell] -->|hex file, options| cli[run-uno]
    test[Test program, here or in another repository] -->|pins, serial, events| lib[uno_emulator]
    cli -->|same interface| lib
    lib -->|instructions, IRQs, timers| simavr[simavr 1.8]
    simavr -->|chip description headers, at build time| avr[avr-libc headers]
```

## Components

```mermaid
flowchart TD
    run[run-uno: src/run-uno.cpp] -->|calls| lib[UnoEmulator]
    t[uno_test: tests/uno_test.cpp] -->|calls| lib
    lib -->|reads the file| hex[HexFile]
    lib -->|delegates| parts[UnoPins, UnoSerial, UnoEvents, UnoSleep, UnoClocks, UnoAdcTriggers, UnoInterrupts, UnoMeasurements, UnoBuses]
    lib -->|runs| sim[simavr static library, patched]
    sim -->|avr_timer_init, avr_uart_init, avr_spi_init, avr_twi_init| own[UnoTimers, UnoUart, UnoSpi, UnoTwi]
    parts -->|tell to stop and resume| own
    parts -->|IRQs, timers, registers| sim
    sketch[tests/sketch] -->|firmware.hex| t
```

- **UnoTimers**, **UnoUart**, **UnoSpi** and **UnoTwi** (`src/`) are the models of the
  timers, the serial port, the SPI and the TWI. They take the place of simavr's
  `avr_timer.c`, `avr_uart.c`, `avr_spi.c` and `avr_twi.c`, and are compiled into the
  simavr library, which calls them. The last three work bit by bit on the pins.
  `UnoParts` is what they share: how a part is made and how it stops its own timers.
  `UartFormat` and `SpiShifter` hold the rules that two of them follow, and
  `TwiMessageSlave` is the device that hears the TWI by messages.
- **patches/** corrects simavr's ADC, comparator, EEPROM, external interrupts, flash
  reads, interrupt response and vectors, ports, single-bit writes, watchdog, and the
  cycle in which loads and stores happen.
  `tools/make-patches.sh` writes them from an edited simavr.
  `cmake/PatchSimavr.cmake` applies them when CMake fetches simavr.
- **uno_emulator** is the library. `UnoEmulator` (`src/UnoEmulator.h`) is its
  interface: it loads the program, runs it, handles restarts and faults, and
  delegates to the parts below. They do not use each other, except where it says so.
  `Atmega328p.h` holds the registers and bits that several of them need.
  - `UnoPins`: Arduino pin numbers to port registers, levels, voltages.
  - `UnoSleep`: what each sleep mode stops, by way of `UnoClocks`, and waking up.
  - `UnoClocks`: stops and resumes parts of the chip, for a sleep mode or for `PRR`.
    Ours stop their own timers when told; it takes them from those of simavr.
  - `UnoRegisters`: the bits of the registers that a program cannot write.
  - `UnoSystem`: `CLKPR`, `MCUCR` and the digital inputs that are turned off.
  - `UnoReset`: why the chip is to be reset, the supply, and the starts of the program.
  - `SimavrStep`: one instruction of simavr, with its own ways put straight.
  - `UnoAdcTriggers`: starts conversions from timers, comparator and pin 2, if
    `UnoClocks` says that the ADC runs.
  - `UnoInterrupts`: interrupts enabled with their flag already up, and those that repeat.
  - `UnoClock`: cycles to seconds and back, with the error of the clock.
  - `UnoSerial`: the USB chip at the other end of the serial port. It puts what is sent
    on pin 0 through `UnoPins`, bit by bit, and reads pin 1.
  - `UnoEvents`: calls at a given time.
  - `UnoBuses`: devices on the SPI and I2C buses that take and give whole bytes.
  - `UnoMeasurements`: untouched RAM and time with interrupts off.
  - `HexFile`: reads Intel HEX, refuses a file that is not whole, and gives all that goes in the flash.
- **run-uno** parses options and prints the serial output and a summary.
- **simavr** is fetched at a pinned commit; `CMakeLists.txt` compiles only the
  ATmega328P and generates the two files simavr's own Makefile would.

`chip()` hands out simavr's `avr_t` for what the class does not wrap.

## Data

All state is in memory, one `UnoEmulator` per simulated board: the simavr chip,
the driven pin levels (`UnoPins`), queued serial input (`UnoSerial`) and events
(`UnoEvents`). The library reads only `.hex` files; `run-uno --eeprom` also
writes one. simavr's logger is process-wide
and is replaced by the constructor.

## Key flows

### Running

1. The constructor reads the file once, puts it in the flash, fills
   RAM with a marker (`0xC5`, used by `untouchedRam`) and attaches the parts.
2. `runUntil` calls `step()` one instruction at a time. While the chip sleeps
   (`UnoSleep::pass`) or is held in reset, it goes from one scheduled action to the next.
3. It returns false when the program crashes or sleeps with interrupts off.

### Restart (watchdog, `reset()` or supply)

```mermaid
sequenceDiagram
    participant R as runUntil
    participant S as simavr
    R->>S: step() (watchdog) or avr_reset
    S-->>R: reset, cycle counter back to 0
    R->>R: afterReset(): restore cycle count and MCUSR
    R->>S: register events again, drive pins again
    R->>R: 65 ms held in reset
    R->>R: at the reset address: started()
    R->>R: call onStart
```

`hang()` writes a jump-to-itself in flash; `started()` restores it.

The reset address is 0, or that of the bootloader after `loadBootloader()`.

## Build and test

CMake 3.19+ builds `uno_emulator` and `run-uno`. When built on its own, `ctest`
compiles `tests/sketch` with PlatformIO (`atmelavr@5.1.0`) and runs `uno_test`
on the result. It does the same with
`tests/conformance` and `conformance_test`, which compare the emulator with a
real UNO (`docs/fidelity-audit.md`). `registers_test` checks each register against
the data sheet (`docs/register-matrix.md`). Consumers use `FetchContent` (`README.md`).
`.github/workflows/test.yml` does both on Linux and macOS, on pull requests and pushes to `main`.

## Unknowns

- Which repositories consume the library.
- `vendor/` and `.claude/` hold assistant tooling, not part of the emulator.
