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
    bool sleeping() const { return asleep; }
    // simavr has reset the chip.
    void restart();

    // Lets the time go by while the chip sleeps, to that cycle at most. False
    // if nothing can wake it up: the interrupts are off, and so is the reset
    // of the watchdog.
    bool pass(avr_cycle_count_t limit);

private:
    void fallAsleep();
    void wakeUp();

    UnoClocks &clocks;
    avr_t *avr = nullptr;
    avr_cycle_count_t awakeAt = 0;
    int mode = 0;
    bool asleep = false, stopped = false, waking = false;
};

// Goes to that cycle, or to the next thing that a part of the chip or an event
// is to do, if it is sooner. Nothing is done with the program.
void passTime(avr_t *avr, avr_cycle_count_t limit);
