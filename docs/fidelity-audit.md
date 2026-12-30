# Fidelity audit: emulator against a real Arduino UNO R3

First audited at `122b24b`, simavr `f44723e` (v1.8). Method: probe sketches run
on the emulator, compared with the ATmega328P datasheet values. Nothing was
compared with a physical board: "real" below means the datasheet.

## Differences found, all fixed

| # | Behaviour | It was | Fixed in |
|---|---|---|---|
| 1 | PWM on pins 3, 9, 10 and 11, phase correct, 490 Hz | no edges, or wrong duty and rate | `src/UnoTimers.cpp` |
| 2 | `pin()` while PWM is on | stayed low | the same, and `patches/simavr-ioport.patch` |
| 3 | `onPin` once per change | twice per change under PWM | `src/UnoPins.cpp`, `patches/simavr-ioport.patch` |
| 4 | ADC conversion, 13 ADC clocks | 2 clocks | `patches/simavr-adc.patch` |
| 5 | UART 8N1, 10 bits per byte | 11 bits | `patches/simavr-uart.patch` |
| 6 | EEPROM write, 3.4 ms busy | instant | `patches/simavr-eeprom.patch` |
| 7 | Sleep modes stop what the datasheet says, and wake after 16384 cycles | all like idle | `src/UnoSleep.cpp` |
| 8 | `PRR` stops the timers | they went on | `src/UnoTimers.cpp` |
| 9 | Temperature sensor | 0 | `setTemperature()` |

Found while fixing them, and fixed too:

- A stopped timer lost its count; clear on compare match raised the overflow flag;
  fast PWM took a new compare value at once instead of at the bottom.
- The ADC divided by 1023 steps, not 1024: 2.5 V read 511, not 512.
- `SLEEP` slept with `SE` clear.
- `lpm` past the end of the flash read outside simavr's memory; it wraps.
- A restart takes 65 ms, as the fuses of the UNO say.

## The board

| Part | Interface |
|---|---|
| Reset button, and the reset when a computer opens the serial port | `reset()` |
| Power off and on, brown-out below 2.7 V, analog reference | `setSupply()` |
| EEPROM from and to outside | `eeprom()`, `setEeprom()` |
| Bootloader: the real Optiboot runs, and can load a program | `loadBootloader()` |
| Tolerance of the ceramic resonator | `setClockError()` |
| Voltages on digital, analog and comparator inputs | `setVoltage()` |

The bootloader is not in this repository: without `loadBootloader()` the program
starts at once, and sees in `MCUSR` a cause that Optiboot would have cleared.

`tests/conformance` checks the first table and `tests/uno_test.cpp` the second;
`ctest` runs both. A difference found later goes in `conformance_test.cpp` as
known, which does not fail the test until it starts to match.

## Matched from the start

Cycle counts of `nop`, `rcall`/`ret`, `mul`, `lds`/`sts`, `push`/`pop`, `lpm`;
toggle by `PINx`; watchdog period and `MCUSR` after it; EEPROM kept across a
watchdog restart; pin-change interrupt; input capture; TWI with no device.

## Still different

- `PRR` stops only the timers, not the ADC, UART, SPI and TWI.
- The ADC cannot be started by a timer, the comparator or an interrupt, only by
  the program, free running or the ADC sleep mode.
- The level of pin 1 does not follow the serial output, nor pin 0 the input. So a
  pin-change interrupt on pin 0 does not wake the chip.
- An edge on pins 2 and 3 wakes the chip from every sleep mode; the datasheet
  promises it only for a low level.
- A compare or top value set below a phase correct counter turns it round at
  once.

## Not checked

SPI timing at high rates, TWI timing and slaves, interrupt latency, `pulseIn`,
UART receive errors and overrun.

## Cannot be exact

Electrical behaviour (rise times, noise, current, floating pins), the contents of
the RAM at power-on, and the ATmega16U2 USB chip as hardware.

simavr's patches have not been offered upstream yet.
