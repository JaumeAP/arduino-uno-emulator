// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoInterrupts.h"

#include <sim_io.h>

// The numbers of the vectors, and the bits of EECR
static constexpr int EE_READY = 22, TWI = 24; // the TWI has its own
static constexpr avr_io_addr_t EECR = 0x3F;
static constexpr uint8_t EEPE = 1 << 1, EERIE = 1 << 3;

void UnoInterrupts::attach(avr_t *chip)
{
    for (int i = 0; i < chip->interrupts.vector_count; i++)
    {
        avr_int_vector_t *vector = chip->interrupts.vector[i];
        avr_irq_t *enable = avr_iomem_getirq(chip, vector->enable.reg, nullptr, vector->enable.bit);
        if (vector->vector == EE_READY)
        {
            eeprom = {chip, vector};
            avr_irq_register_notify(enable, onEepromEnable, this);
            avr_irq_register_notify(vector->irq + AVR_INT_IRQ_PENDING, onEepromServed, this);
            continue;
        }
        if (vector->vector == TWI) continue;
        all.push_back({chip, vector});
        avr_irq_register_notify(enable, onEnable, &all.back());
    }
}

void UnoInterrupts::onEnable(avr_irq_t *, uint32_t enabled, void *param)
{
    const Enabled &interrupt = *(Enabled *)param;
    if (enabled && avr_regbit_get(interrupt.avr, interrupt.vector->raised))
        avr_raise_interrupt(interrupt.avr, interrupt.vector);
}

// The EEPROM has no flag: the cause is that nothing is being written.
void UnoInterrupts::onEepromEnable(avr_irq_t *, uint32_t enabled, void *param)
{
    if (enabled) ((UnoInterrupts *)param)->eepromReady();
}

void UnoInterrupts::onEepromServed(avr_irq_t *, uint32_t pending, void *param)
{
    if (!pending) ((UnoInterrupts *)param)->eepromReady();
}

void UnoInterrupts::eepromReady()
{
    if ((eeprom.avr->data[EECR] & (EERIE | EEPE)) == EERIE) avr_raise_interrupt(eeprom.avr, eeprom.vector);
}
