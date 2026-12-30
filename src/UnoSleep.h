// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

#include "UnoClocks.h"

// The sleep modes, which simavr does not tell apart: what each one stops, and
// how long the chip takes to wake up.
class UnoSleep
{
public:
    explicit UnoSleep(UnoClocks &clocks) : clocks(clocks) {}
    UnoSleep(const UnoSleep &) = delete;
    UnoSleep &operator=(const UnoSleep &) = delete;

    void attach(avr_t *chip) { avr = chip; }
    // A wake-up is on its way, or yet to come.
    bool sleeping() const { return state != State::AWAKE; }
    // simavr has reset the chip.
    void restart();

    enum Slept
    {
        ASLEEP,  // some time has gone by
        TO_RUN,  // the chip has something to run
        FOR_EVER // nothing can wake it: interrupts off, and no watchdog reset
    };
    // Lets the time go by while the chip sleeps, to that cycle at most.
    Slept pass(avr_cycle_count_t limit);

private:
    enum class State
    {
        AWAKE,
        ASLEEP,
        WAKING // the clock is starting, until awakeAt
    };
    void fallAsleep();
    void wakeUp();

    UnoClocks &clocks;
    avr_t *avr = nullptr;
    avr_cycle_count_t awakeAt = 0;
    int mode = 0;
    State state = State::AWAKE;
};

// Goes to that cycle, or to the next thing that a part of the chip or an event
// is to do, if it is sooner. Nothing is done with the program.
void passTime(avr_t *avr, avr_cycle_count_t limit);
