# Architecture principles: arduino-uno-emulator

Maintained by architecture-review. Edit freely; later reviews read this first.

## Context
A C++ library and a CLI that run Arduino UNO programs on simavr, used to test
firmware without a board. One author. (inferred: README.md, git log)

## Drivers (most important first)
1. A test never passes or behaves on a program other than the one given. (assumed)
2. The library never ends the host test process. (inferred: UnoEmulator.cpp
   guards against simavr doing so)
3. The build is reproducible with nothing installed for simavr. (inferred:
   pinned commit in CMakeLists.txt; simavr is corrected by `patches/`)
4. It works on macOS as well as Linux; CI runs both.
   (confirmed by user, 2026-12-29)

## Principles
- `src/UnoEmulator.h` is the whole interface. (stated: README.md)
- Errors reach the caller as exceptions. (inferred: constructor, pin checks)
- Pins, serial, events and measurements each have their own class;
  `UnoEmulator` only loads, runs, restarts and delegates. (confirmed by user,
  2026-12-29)

## Accepted trade-offs
- None.

## Not worth reviewing
- `vendor/`

## Open questions
- The order of drivers 1 to 3 is assumed, not confirmed.
