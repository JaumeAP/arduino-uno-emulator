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
    lib -->|checks the file| hex[HexFile]
    lib -->|delegates| parts[UnoPins, UnoSerial, UnoEvents, UnoMeasurements]
    lib -->|runs| sim[simavr static library]
    parts -->|IRQs, timers, registers| sim
    sketch[tests/sketch] -->|firmware.hex| t
```

- **uno_emulator** is the library. `UnoEmulator` (`src/UnoEmulator.h`) is its
  interface: it loads the program, runs it, handles restarts and faults, and
  delegates to the parts below, which do not use each other.
  - `UnoPins`: Arduino pin numbers to port registers, levels, analog inputs.
  - `UnoSerial`: the UART both ways.
  - `UnoEvents`: calls at a given time.
  - `UnoMeasurements`: untouched RAM and time with interrupts off.
  - `HexFile`: whether a file is whole Intel HEX.
- **run-uno** parses options and prints the serial output and a summary.
- **simavr** is fetched at a pinned commit; `CMakeLists.txt` compiles only the
  ATmega328P and generates the two files simavr's own Makefile would.

`chip()` hands out simavr's `avr_t` for what the class does not wrap.

## Data

All state is in memory, one `UnoEmulator` per simulated board: the simavr chip,
the driven pin levels (`UnoPins`), queued serial input (`UnoSerial`) and events
(`UnoEvents`). The only file read is the `.hex`. simavr's logger is process-wide
and is replaced by the constructor.

## Key flows

### Running

1. The constructor checks the file, loads it with `sim_setup_firmware`, fills
   RAM with a marker (`0xC5`, used by `untouchedRam`) and hooks the UART and the
   timer flag registers.
2. `runUntil` calls `avr_run` one instruction at a time.
3. It returns false when the program crashes or sleeps with interrupts off.

### Restart (watchdog or `hang()`)

```mermaid
sequenceDiagram
    participant R as runUntil
    participant S as simavr
    R->>S: avr_run
    S-->>R: reset, cycle counter back to 0
    R->>R: restore cycle count
    R->>R: at pc 0: started()
    R->>S: register events again, drive pins again
    R->>R: call onStart
```

`hang()` writes a jump-to-itself in flash; `started()` restores it.

### Workaround in simavr

A write to TIFR0..TIFR2 goes to `onTimerFlagWrite`, which also removes cleared
interrupts from simavr's pending queue.

## Build and test

CMake 3.18+ builds `uno_emulator` and `run-uno`. When built on its own, `ctest`
compiles `tests/sketch` with PlatformIO (`atmelavr@5.1.0`) and runs `uno_test`
on the result. It does the same with
`tests/conformance` and `conformance_test`, which compare the emulator with a
real UNO (`docs/fidelity-audit.md`). Consumers use `FetchContent` (`README.md`).
`.github/workflows/test.yml` does both on Linux and macOS, on pull requests and pushes to `main`.

## Unknowns

- Behaviour on macOS (`README.md` says not run yet).
- Which repositories consume the library.
- `vendor/` and `.claude/` hold assistant tooling, not part of the emulator.
