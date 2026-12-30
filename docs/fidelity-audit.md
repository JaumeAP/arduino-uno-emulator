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
| 5 | UART 8N1, 10 bits per byte | 11 bits | `src/UnoUart.cpp` |
| 6 | EEPROM write, 3.4 ms busy | instant | `patches/simavr-eeprom.patch` |
| 7 | Sleep modes stop what the datasheet says, and wake after 16384 cycles | all like idle | `src/UnoSleep.cpp` |
| 8 | `PRR` stops the timers | they went on | `src/UnoTimers.cpp` |
| 9 | Temperature sensor | 0 | `setTemperature()` |
| 10 | `PRR` stops the ADC, UART, SPI and TWI too, and closes the registers of what it stops | they went on | `src/UnoClocks.cpp` |
| 11 | ADC started by a timer, the comparator or pin 2, 13.5 ADC clocks | only free running | `src/UnoAdcTriggers.cpp`, `patches/simavr-adc.patch` |
| 12 | Pins 0 and 1 follow the serial port, and pin 0 can wake the chip | they did not move | `src/UnoUart.cpp`, `src/UnoSerial.cpp` |
| 13 | UART framing, parity and overrun errors | input never lost, no errors | `src/UnoUart.cpp` |
| 14 | SPI on pins 10 to 13, collisions, slave, losing the bus | whole bytes, no pins | `src/UnoSpi.cpp` |
| 15 | TWI start and address take 1 and 9 bits, and stop 1 | instant | `src/UnoTwi.cpp` |
| 16 | Interrupt response of 4 cycles, 8 from sleep | 0 | `patches/simavr-interrupts.patch`, `src/UnoSleep.cpp` |
| 17 | A top set below a phase correct counter: it goes on up | it turned round at once | `src/UnoTimers.cpp` |
| 18 | TWI on A4 and A5: slave, general call, arbitration, clock stretching | whole bytes, no pins, master only | `src/UnoTwi.cpp` |
| 19 | UART synchronous and SPI master modes, XCK on pin 4 | missing | `src/UnoUart.cpp` |
| 20 | The computer reads pin 1 at its own rate, and sends without waiting | got the byte of the chip | `src/UnoSerial.cpp`, `setSerialRate()` |
| 21 | Loads, stores, `SBI` and `CBI` reach a register in their second cycle | in the first | `patches/simavr-core.patch` |

Found while fixing them, and fixed too:

- A stopped timer lost its count; clear on compare match raised the overflow flag;
  fast PWM took a new compare value at once instead of at the bottom.
- The ADC divided by 1023 steps, not 1024: 2.5 V read 511, not 512.
- `SLEEP` slept with `SE` clear.
- `lpm` past the end of the flash read outside simavr's memory; it wraps.
- A restart takes 65 ms, as the fuses of the UNO say.
- Writing a 1 to a flag of `EIFR` set it, and `ACO` could be written.
- An interrupt enabled with its flag already up did not come, and those of the
  UART, the TWI and the EEPROM came once, not for as long as their cause lasts.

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

## Where the datasheet is not enough

- It says that only a low level on pins 2 and 3 wakes the chip from the deep
  modes. Here an edge does too: a [forum post](https://forum.arduino.cc/t/which-external-interrupt-to-wake-328p/175621?page=2)
  quotes an Atmel engineer who calls that note a mistake, and a user who measured it.
  That is second hand; not tried here on a board.
- It does not say what a phase correct counter above its top does. Here it goes
  up to the end, and then from 0, as nothing matches on the way.
- `DOR` goes with the byte that follows the lost ones, as the datasheet puts it.
  Which byte is lost is a deduction: the one in the shift register.
- When the first bit starts after a write to `UDR0` or `SPDR` is not said: here at once.

## Choices left to the caller

- Without `setSerialRate()` the other end of the serial port uses the rate of the
  program, and `sendSerial()` waits for the program to switch the port on. With a
  rate it is a computer: it neither follows the program nor waits.
- A device on the I2C bus is wired to pins 18 and 19, where it sees and moves
  each bit, or is given to `addI2cDevice()`: then it takes whole bytes, answers
  at once, and can only be a slave. `onSpi()` does the same for SPI.

## Cannot be exact

Electrical behaviour (rise times, noise, current, floating pins), the contents of
the RAM at power-on, and the ATmega16U2 USB chip as hardware.

simavr's patches have not been offered upstream yet.
