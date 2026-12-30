// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include <sim_avr.h>

// One instruction of simavr, and what it says in its own ways put straight.
struct Step
{
    enum Kind
    {
        RAN,
        RESET, // simavr has reset the chip, at `cycle` and with `mcusr`
        STOPPED // the program is over
    } kind;
    avr_cycle_count_t cycle;
    uint8_t mcusr;
};
Step step(avr_t *avr);
