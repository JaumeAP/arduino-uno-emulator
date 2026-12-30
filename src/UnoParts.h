// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <vector>

#include <avr_ioport.h>
#include <sim_avr.h>
#include <sim_interrupts.h>

// What the parts of the chip that are written here, in place of simavr's, have
// in common: UnoTimers, UnoUart,
// UnoSpi and UnoTwi.
//
// A sleep mode and PRR stop a part by taking away its cycle timers, which
// UnoClocks knows by their parameter: it has to be the avr_io_t of the part.
// A timer registered with any other parameter goes on while the part is stopped,
// which is only right for what must still be seen then, as the lines of the TWI.

// They hear these through avr_ioctl(), and answer -1 so that all of them do.
enum : uint32_t
{
    STOP_CLOCK = AVR_IOCTL_DEF('u', 'n', 'o', 's'), // with a StopClock
    RELEASE = AVR_IOCTL_DEF('u', 'n', 'o', 'r')     // with a Released
};

// How simavr calls the kinds of part.
static constexpr const char *UART_KIND = "uart", *SPI_KIND = "spi", *TWI_KIND = "twi";

// The part of that kind loses its clock, or has it back.
struct StopClock
{
    const char *kind;
    bool stopped;
};

// Where the parts leave themselves to be deleted.
using Released = std::vector<std::shared_ptr<void>>;

// avr_terminate(), and the parts, which are not simavr's.
void endChip(avr_t *avr);

// Clears the flag of an interrupt, and the interrupt with it.
void cancelInterrupt(avr_t *avr, avr_int_vector_t *vector);

// An interrupt that lasts as long as its flag: it comes again if its routine
// leaves the flag up.
struct LastingInterrupt
{
    avr_t *avr;
    avr_int_vector_t *vector;

    // Once, when the chip is made; this must not move after that.
    void attach(avr_t *chip, avr_int_vector_t *of);
    // Also with the flag as it was, when the bit that enables it changes.
    void set(bool flag);
    bool flag() const { return avr_regbit_get(avr, vector->raised); }
};

avr_ioport_t *portOf(avr_t *avr, char name);
