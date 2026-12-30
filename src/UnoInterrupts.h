// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <list>
#include <vector>

#include <sim_avr.h>

// What simavr leaves out of the interrupts of its own parts: one that is enabled
// with its flag already up comes at once, and that of the EEPROM comes again and
// again until its cause goes.
class UnoInterrupts
{
public:
    UnoInterrupts() = default;
    UnoInterrupts(const UnoInterrupts &) = delete;
    UnoInterrupts &operator=(const UnoInterrupts &) = delete;

    void attach(avr_t *chip);
    // simavr has reset the chip.
    void restart();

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
    std::vector<avr_irq_t *> enables; // simavr's, of the bits that enable
    Enabled eeprom = {};
};
