// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <list>

#include <sim_avr.h>

#include "UnoParts.h"

// What simavr leaves out of the interrupts of its own parts: one that is enabled
// with its flag already up comes at once, and those of the TWI and of the EEPROM
// come again and again until their cause goes.
class UnoInterrupts
{
public:
    UnoInterrupts() = default;
    UnoInterrupts(const UnoInterrupts &) = delete;
    UnoInterrupts &operator=(const UnoInterrupts &) = delete;

    void attach(avr_t *chip);

private:
    struct Enabled
    {
        avr_t *avr;
        avr_int_vector_t *vector;
    };

    static void onEnable(avr_irq_t *, uint32_t enabled, void *param);
    static void onEepromEnable(avr_irq_t *, uint32_t enabled, void *param);
    static void onEepromServed(avr_irq_t *, uint32_t pending, void *param);
    void eepromReady();

    std::list<Enabled> all;
    LastingInterrupt twi = {};
    Enabled eeprom = {};
};
