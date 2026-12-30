// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <vector>

#include <sim_avr.h>

// The sleep modes, which simavr does not tell apart: what each one stops, and
// how long the chip takes to wake up.
class UnoSleep
{
public:
    UnoSleep() = default;
    UnoSleep(const UnoSleep &) = delete;
    UnoSleep &operator=(const UnoSleep &) = delete;

    void attach(avr_t *chip) { avr = chip; }
    // simavr has reset the chip.
    void restart();

    // Lets the time go by while the chip sleeps, to that cycle at most. False
    // if nothing can wake it up: the interrupts are off, and so is the reset
    // of the watchdog.
    bool pass(avr_cycle_count_t limit);
    // In a mode that stops the clock of the serial port.
    bool deep() const { return stopped; }

private:
    // Something that a part of the chip was to do later.
    struct Pending
    {
        avr_cycle_timer_t action;
        void *param;
        avr_cycle_count_t cycle;
        bool runsOn; // its time does not stop
    };

    void fallAsleep();
    void wakeUp();

    avr_t *avr = nullptr;
    std::vector<Pending> pending;
    avr_cycle_count_t asleepSince = 0, awakeAt = 0;
    int mode = 0;
    bool asleep = false, stopped = false, waking = false;
};

// Goes to that cycle, or to the next thing that a part of the chip or an event
// is to do, if it is sooner. Nothing is done with the program.
void passTime(avr_t *avr, avr_cycle_count_t limit);
