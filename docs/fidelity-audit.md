# Fidelity audit: emulator against a real Arduino UNO R3

Audited at `122b24b`, simavr `f44723e` (v1.8). Method: probe sketches run on the
emulator, compared with the ATmega328P datasheet values. Nothing was compared
with a physical board.

## Confirmed differences

| # | Behaviour | Real chip | Emulator | Cause |
|---|---|---|---|---|
| 1 | PWM on pins 9, 10 (Timer1) and 3, 11 (Timer2), phase-correct | 490 Hz, chosen duty | 9, 10: wrong duty and rate; 3, 11: no edges | simavr timer model (cause not traced) |
| 2 | `pin()` while PWM is on | follows the waveform | pin 9 always low (pin 5 works) | follows from 1 |
| 3 | `onPin` under PWM | once per change | twice per change (pin 5) | not traced |
| 4 | ADC conversion, /128 | about 112 us per `analogRead` | about 18 us | `avr_adc.c`: 2 prescaler periods, not 13 |
| 5 | UART 8N1 | 10 bits per byte | 11 bits, 10 % slower | `avr_uart.c` always adds a parity bit |
| 6 | EEPROM write | 3.4 ms busy | instant | `avr_eeprom.c` clears `EEPE` at once |
| 7 | Power-down sleep | timers stop | Timer0 wakes the chip | sleep modes not modelled |
| 8 | `PRR` | stops the peripheral | Timer0 keeps counting | not modelled |
| 9 | Temperature sensor | about 300 (314 mV at 25 C) | 0 | no input, not exposed |

Upstream simavr (`56ceb63`, 42 commits later) still has 4, 5 and 6 and has no
change in the timer code.

## Matched

Cycle counts of `nop`, `rcall`/`ret`, `mul`, `lds`/`sts`, `push`/`pop`, `lpm`;
toggle by `PINx`; ADC values with AVcc and 1.1 V references and bandgap;
watchdog period and `MCUSR` after it; EEPROM kept across a watchdog restart;
pin-change interrupt; input capture; fast PWM duty and rate (Timer0); TWI with no
device.

## Missing from the board (no way to do it today)

- Reset button, and the DTR reset when the serial port is opened.
- Power off and on again, keeping EEPROM; loading and saving EEPROM.
- Optiboot: on an external reset it waits about 1 s and passes on no `MCUSR`.
- Clock tolerance of the ceramic resonator.
- Voltages on digital inputs and on the comparator pins.
- Brown-out reset.

## Not checked

SPI timing at high rates, TWI timing and slaves, interrupt latency, Timer1 modes
other than those above, `tone`, `pulseIn`, UART receive errors and overrun,
analog pins used as digital inputs, fuses and the boot section.

## Cannot be exact

Electrical behaviour (rise times, noise, current, floating pins) and the
ATmega16U2 USB chip as hardware.

## Proposed order

0. **Conformance suite**: one sketch and check per row above. If a real UNO is
   available, run the same `.hex` on it and compare the serial output.
1. **Timing**: rows 3 to 6.
2. **PWM**: rows 1 and 2.
3. **Power**: rows 7 and 8.
4. **Board**: reset, power cycle, EEPROM, temperature, bootloader, clock.

Step 0 is `tests/conformance`, run by `ctest`: a difference in the tables above is
marked known there, and the mark goes when it is fixed.

simavr fixes would live as patch files in this repository, applied by
`FetchContent`, and be offered upstream.
