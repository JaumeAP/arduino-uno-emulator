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
   pinned commit in CMakeLists.txt)
4. It works on macOS as well as Linux; only Linux has been run so far.
   (confirmed by user, 2026-12-29)

## Principles
- `src/UnoEmulator.h` is the whole interface. (stated: README.md)
- Errors reach the caller as exceptions. (inferred: constructor, pin checks)
- `UnoEmulator` is to be split: pins, serial, events and measurements should
  not stay in one class. (confirmed by user, 2026-12-29)

## Accepted trade-offs
- None.

## Not worth reviewing
- `vendor/`

## Open questions
- The order of drivers 1 to 3 is assumed, not confirmed.
