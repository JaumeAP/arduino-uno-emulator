# Register matrix: emulator against the data sheet

73 registers of the "Register Summary" of DS40002061B (`docs/references.md`).
Left out: `PINB`, `PINC`, `PIND`, `SPDR`, `UDR0` and `SPMCSR`, whose reads depend on
what is outside or on flags, and the 16-bit `TCNT1`, `ICR1`, `OCR1A` and `OCR1B`. Compared on 2026-12-30; nothing here was measured on a board.

"Reset" and "After 0xFF" are what the data sheet says, in hexadecimal, and
`tests/registers_test.cpp` checks that the emulator reads them. "Named in" says
which test programs, `tests/conformance` or `tests/sketch`, use the register by
name. It does not mean that every bit and mode of it is tested, and the Arduino
core uses some that are not named.

## Differences found by this matrix

Fixed (`src/UnoRegisters.cpp`): reserved bits kept what was written to them in 33
registers, `ADCL` and `ADCH` could be written, and writing 1 set a flag of `MCUSR`.

Not fixed:

- `CLKPR` does not change the clock.
- `MCUCR`: `PUD` does not turn the pull-ups off, and `IVSEL` does not move the vectors.
- `EECR`: `EEPM1:0` does not choose erase only or write only.
- `OSCCAL` and `DIDR0`, `DIDR1` have no effect.
- `WDTCSR`: writing `WDCE` and `WDE` together does not leave `WDE` set, as the data sheet says it does.

## Matrix

| Register | Address | Reset | After 0xFF | Named in |
|---|---|---|---|---|
| `DDRB` | 24 | 00 | FF | conformance |
| `PORTB` | 25 | 00 | FF | conformance |
| `DDRC` | 27 | 00 | 7F | not named |
| `PORTC` | 28 | 00 | 7F | not named |
| `DDRD` | 2A | 00 | FF | conformance |
| `PORTD` | 2B | 00 | FF | not named |
| `TIFR0` | 35 | 00 | 00 | not named |
| `TIFR1` | 36 | 00 | 00 | conformance |
| `TIFR2` | 37 | 00 | 00 | conformance |
| `PCIFR` | 3B | 00 | 00 | conformance, sketch |
| `EIFR` | 3C | 00 | 00 | conformance |
| `EIMSK` | 3D | 00 | 03 | conformance |
| `GPIOR0` | 3E | 00 | FF | not named |
| `EECR` | 3F | 00 | 3C | conformance |
| `EEDR` | 40 | 00 | FF | not named |
| `EEARL` | 41 | undefined | FF | not named |
| `EEARH` | 42 | undefined | 03 | not named |
| `GTCCR` | 43 | 00 | 83 | not named |
| `TCCR0A` | 44 | 00 | F3 | not named |
| `TCCR0B` | 45 | 00 | 0F | not named |
| `TCNT0` | 46 | 00 | FF | not named |
| `OCR0A` | 47 | 00 | FF | not named |
| `OCR0B` | 48 | 00 | FF | not named |
| `GPIOR1` | 4A | 00 | FF | not named |
| `GPIOR2` | 4B | 00 | FF | not named |
| `SPCR` | 4C | 00 | FF | conformance |
| `SPSR` | 4D | 00 | 01 | conformance |
| `ACSR` | 50 | 00 | CF | sketch |
| `SMCR` | 53 | 00 | 0F | not named |
| `MCUSR` | 54 | 01 | 01 | conformance, sketch |
| `MCUCR` | 55 | 00 | not tested: timed sequences (`BODS`, `IVCE`) | **not emulated**: `PUD`, `IVSEL` |
| `SPL` | 5D | FF | FF | not named |
| `SPH` | 5E | 08 | not tested: the data sheet gives both 3 and 8 bits | not named |
| `SREG` | 5F | 00 | FF | not named |
| `WDTCSR` | 60 | 00 | not tested: timed sequence | conformance |
| `CLKPR` | 61 | 00 | not tested: timed sequence | **not emulated** |
| `PRR` | 64 | 00 | EF | conformance |
| `OSCCAL` | 66 | undefined | FF | **not emulated** |
| `PCICR` | 68 | 00 | 07 | conformance, sketch |
| `EICRA` | 69 | 00 | 0F | conformance |
| `PCMSK0` | 6B | 00 | FF | conformance |
| `PCMSK1` | 6C | 00 | 7F | not named |
| `PCMSK2` | 6D | 00 | FF | sketch |
| `TIMSK0` | 6E | 00 | 07 | conformance |
| `TIMSK1` | 6F | 00 | 27 | conformance |
| `TIMSK2` | 70 | 00 | 07 | conformance |
| `ADCL` | 78 | 00 | 00 | conformance, sketch |
| `ADCH` | 79 | 00 | 00 | conformance, sketch |
| `ADCSRA` | 7A | 00 | EF | conformance, sketch |
| `ADCSRB` | 7B | 00 | 47 | conformance, sketch |
| `ADMUX` | 7C | 00 | EF | conformance, sketch |
| `DIDR0` | 7E | 00 | 3F | **not emulated** |
| `DIDR1` | 7F | 00 | 03 | **not emulated** |
| `TCCR1A` | 80 | 00 | F3 | conformance |
| `TCCR1B` | 81 | 00 | DF | conformance |
| `TCCR1C` | 82 | 00 | 00 | not named |
| `TWBR` | B8 | 00 | FF | not named |
| `TWSR` | B9 | F8 | FB | conformance |
| `TWAR` | BA | FE | FF | conformance |
| `TWDR` | BB | FF | FF | conformance |
| `TWCR` | BC | 00 | not tested: strobes and flags | conformance |
| `TWAMR` | BD | 00 | FE | not named |
| `TCCR2A` | B0 | 00 | F3 | conformance |
| `TCCR2B` | B1 | 00 | 0F | conformance |
| `TCNT2` | B2 | 00 | FF | conformance |
| `OCR2A` | B3 | 00 | FF | not named |
| `OCR2B` | B4 | 00 | FF | not named |
| `ASSR` | B6 | 00 | 60 | not named |
| `UCSR0A` | C0 | 20 | 23 | conformance, sketch |
| `UCSR0B` | C1 | 00 | FD | conformance |
| `UCSR0C` | C2 | 06 | FF | conformance |
| `UBRR0L` | C4 | 00 | FF | not named |
| `UBRR0H` | C5 | 00 | 0F | not named |
