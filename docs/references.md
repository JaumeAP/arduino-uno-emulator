# References for the emulation

What the maker publishes about the ATmega328P and the UNO R3, and the test
suites that can check an emulator. Links checked on 2026-12-30 unless marked
"not opened". The documents are copyrighted: they are linked, not copied.

## ATmega328P (Microchip)

| Document | What it gives | Link |
|---|---|---|
| Data sheet DS40002061B, 653 pages | Registers, peripherals, timings, electrical characteristics | [PDF](https://ww1.microchip.com/downloads/aemDocuments/documents/MCU08/ProductDocuments/DataSheets/ATmega48A-PA-88A-PA-168A-PA-328-P-DS-DS40002061B.pdf) |
| Errata and clarifications DS80000855C, 2024 | Silicon faults, corrections to the data sheet | [PDF](https://ww1.microchip.com/downloads/aemDocuments/documents/MCU08/ProductDocuments/Errata/ATmega48APA88APA168APA328P-SiliConErrataClarif-DS80000855.pdf) |
| AVR instruction set manual DS40002198C | Every instruction, its flags and cycles | [PDF](https://ww1.microchip.com/downloads/aemDocuments/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf) |
| ATmega device pack 2.4.522 | Registers and bits in machine-readable form (ATDF) | [atpack](http://packs.download.atmel.com/Atmel.ATmega_DFP.2.4.522.atpack) |
| IBIS and BSDL models | Pin electrical behaviour, boundary scan | not found for this part; [product page](https://www.microchip.com/en-us/product/atmega328p) (not opened) |

## Arduino UNO R3

| Document | What it gives | Link |
|---|---|---|
| Product reference manual A000066 | Board description | [PDF](https://docs.arduino.cc/resources/datasheets/A000066-datasheet.pdf) |
| Schematic, 2 pages | Resonator CSTCE16M0V53-R0, resistors, capacitors, ATmega16U2 wiring | [PDF](https://docs.arduino.cc/resources/schematics/A000066-schematics.pdf) |
| Arduino AVR core | Core, libraries, Optiboot source and `.hex`, ATmega16U2 firmware | [repository](https://github.com/arduino/ArduinoCore-avr) (not opened; PlatformIO `framework-arduino-avr` 5.2.0 holds a copy) |

## Silicon faults (DS80000855C) and the emulator

| Fault | ATmega328/P revisions | Emulated |
|---|---|---|
| The 32 kHz oscillator is inaccurate, and useless as system clock | A, B | no; the UNO has no 32 kHz crystal |
| TWI slave: data setup time of the first bit after ACK may be too short | D | no |
| Setting `ACME` with `MUX3` set turns all multiplexers off until `ACME` is cleared | A, B, D | the comparator only: its negative input reads 0 V, a choice, as a floating input has no set value |

The same document changes the reset delay of every clock choice from 14 CK to
19 CK.

## Test suites

| Suite | Checks | State here |
|---|---|---|
| `tests/conformance` | Behaviour against the data sheet | run by `ctest` |
| `tests/uno_test.cpp` | The board and the public API | run by `ctest` |
| [simavr `tests/`](https://github.com/buserror/simavr) | Its peripherals, mostly on other AVRs; only `atmega328_jsys` and `atmega328p_ivsel` are for the 328 | fetched with simavr, not run |
| [avr8js](https://github.com/wokwi/avr8js) tests | CPU and peripherals of a TypeScript emulator | not opened |
| [avr8js-parity](https://github.com/michaelnavazhylau/avr8js-parity) | The same, converted: 14 suites, 347 cases, says its summary | not opened |
| [avrcore](https://github.com/TheModelStudent/avrcore) | Decoder over all 65536 words | not opened |
| [avrtest](https://github.com/sprintersb/atest) | Core simulator for the avr-gcc test suite | not opened |

The search found no published suite that records the answers of a real
ATmega328P. To get them, `tests/conformance` has to run on a board.
