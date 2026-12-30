// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <memory>
#include <vector>

#include <avr_ioport.h>
#include <sim_avr.h>
#include <sim_interrupts.h>

// What the parts of the chip that are written here, in place of simavr's, have
// in common: UnoTimers, UnoUart,
// UnoSpi and UnoTwi.
//
// A sleep mode and PRR stop a part with a StopClock: each one says which of its
// cycle timers go with its clock, and ClockStop keeps them until it is back.
// What must still be seen then, as the lines of the TWI, goes on.

// They hear these through avr_ioctl(), and answer -1 so that all of them do.
enum : uint32_t
{
    STOP_CLOCK = AVR_IOCTL_DEF('u', 'n', 'o', 's'), // with a StopClock
    RELEASE = AVR_IOCTL_DEF('u', 'n', 'o', 'r')     // with a Released
};

// How simavr calls the kinds of part. Its timers are all "timer": TIMER2_KIND
// is only for the clock of the one that can go on in a sleep mode.
static constexpr const char *UART_KIND = "uart", *SPI_KIND = "spi", *TWI_KIND = "twi", *TIMER_KIND = "timer",
                            *TIMER2_KIND = "timer2";

// The part of that kind loses its clock, or has it back.
struct StopClock
{
    const char *kind;
    bool stopped;
};

// The clock of a part, and what waits for it. `io` is the parameter of the
// timers of the part.
struct ClockStop
{
    bool stopped = false;

    // A request for this part.
    void handle(avr_io_t *io, const StopClock &request, std::initializer_list<avr_cycle_timer_t> timers);
    // simavr has reset the chip.
    void restart()
    {
        stopped = false;
        parked.clear();
    }

private:
    struct Parked
    {
        avr_cycle_timer_t action;
        avr_cycle_count_t left;
    };
    std::vector<Parked> parked;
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

// Makes a part for simavr, with `irqCount` IRQs that others find by
// `irqRequest`. T has its avr_io_t first, as `io`, and stopClock() for the
// requests to stop one, which may not be for it.
template <typename T>
T *makePart(avr_t *avr, const char *kind, const char *const *irqNames, uint32_t irqRequest, int irqCount,
            void (*reset)(avr_io_t *))
{
    T *part = new T();
    part->io.kind = kind;
    part->io.irq_names = const_cast<const char **>(irqNames);
    part->io.reset = reset;
    part->io.ioctl = [](avr_io_t *io, uint32_t request, void *param) {
        if (request == STOP_CLOCK) ((T *)io)->stopClock(*(StopClock *)param);
        if (request == RELEASE) ((Released *)param)->emplace_back((T *)io);
        return -1;
    };
    avr_register_io(avr, &part->io);
    avr_io_setirqs(&part->io, irqRequest, irqCount, nullptr);
    return part;
}
