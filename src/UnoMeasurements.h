// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

// What is measured while the program runs: the RAM it never uses and the time
// it keeps the interrupts off.
class UnoMeasurements
{
public:
    // Before the program runs: it marks the RAM.
    void attach(avr_t *chip);
    void restart() { measuringOff = false; }
    // After each instruction.
    void watch();

    int untouchedRam() const;
    double longestInterruptsOffUs() const { return longestOffUs; }
    void measureInterruptsOff() { measuringOff = true; }

private:
    avr_t *avr = nullptr;
    bool measuringOff = false, off = false;
    avr_cycle_count_t offSince = 0;
    double longestOffUs = 0;
};
