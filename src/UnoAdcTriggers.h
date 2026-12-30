// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <list>

#include <sim_avr.h>

#include "UnoClocks.h"

// What starts a conversion without the program, by ADATE and ADTS: the analog
// comparator, the interrupt of pin 2 and the timers. simavr has only the free
// running mode.
class UnoAdcTriggers
{
public:
    explicit UnoAdcTriggers(const UnoClocks &clocks) : clocks(clocks) {}
    UnoAdcTriggers(const UnoAdcTriggers &) = delete;
    UnoAdcTriggers &operator=(const UnoAdcTriggers &) = delete;

    void attach(avr_t *chip);
    void restart() { selected = 0; }

private:
    struct Source
    {
        UnoAdcTriggers *owner;
        int number; // in ADTS
    };

    static void onFlag(avr_irq_t *, uint32_t value, void *param);
    static void onSelection(avr_irq_t *, uint32_t value, void *param);
    void trigger();

    const UnoClocks &clocks;
    avr_t *avr = nullptr;
    std::list<Source> sources;
    int selected = 0;
};
