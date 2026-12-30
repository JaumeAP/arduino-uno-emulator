// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

// What is measured while the program runs: the RAM it never uses and the time
// it keeps the interrupts off.
class UnoMeasurements
{
public:
    void attach(avr_t *chip) { avr = chip; }
    // At power-on, before the program runs. What a real RAM holds then is not
    // known; this marks it.
    void fillRam();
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
