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

## Principles
- `src/UnoEmulator.h` is the whole interface. (stated: README.md)
- Errors reach the caller as exceptions. (inferred: constructor, pin checks)

## Accepted trade-offs
- One class holds pins, serial, events and measurements: it is small.

## Not worth reviewing
- `vendor/`

## Open questions
- Should CI run the tests on every push? (not decided)
