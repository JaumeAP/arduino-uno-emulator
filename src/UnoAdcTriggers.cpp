// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoAdcTriggers.h"

#include <avr_adc.h>
#include <sim_interrupts.h>
#include <sim_io.h>

// ATmega328P data space
static constexpr avr_io_addr_t ADCSRA = 0x7A, ADCSRB = 0x7B;
static constexpr uint8_t ADATE = 1 << 5, ADEN = 1 << 7;

// The flags, in the order of ADTS: each one starts a conversion when it goes up,
// whether its interrupt is enabled or not.
struct Flag
{
    uint8_t vector;
    avr_io_addr_t address;
    int bit;
};
static constexpr Flag FLAGS[8] = {
    {},            // free running
    {23, 0x50, 4}, // analog comparator
    {1, 0x3C, 0},  // INT0
    {14, 0x35, 1}, // Timer0 compare A
    {16, 0x35, 0}, // Timer0 overflow
    {12, 0x36, 2}, // Timer1 compare B
    {13, 0x36, 0}, // Timer1 overflow
    {10, 0x36, 5}, // Timer1 capture
};

void UnoAdcTriggers::attach(avr_t *chip)
{
    avr = chip;
    for (int number = 1; number < 8; number++)
    {
        sources.push_back({this, number});
        avr_irq_register_notify(avr_get_interrupt_irq(avr, FLAGS[number].vector) + AVR_INT_IRQ_FLAG, onFlag,
                                &sources.back());
    }
    avr_irq_register_notify(avr_iomem_getirq(avr, ADCSRB, nullptr, AVR_IOMEM_IRQ_ALL), onSelection, this);
}

void UnoAdcTriggers::onFlag(avr_irq_t *, uint32_t, void *param)
{
    const Source &source = *(Source *)param;
    if (source.owner->selected == source.number) source.owner->trigger();
}

// Going to a source that is already up is an edge too.
void UnoAdcTriggers::onSelection(avr_irq_t *, uint32_t value, void *param)
{
    UnoAdcTriggers &triggers = *(UnoAdcTriggers *)param;
    const auto isUp = [&](int number) {
        return number && ((triggers.avr->data[FLAGS[number].address] >> FLAGS[number].bit) & 1);
    };
    const int before = triggers.selected;
    triggers.selected = value & 7;
    if (!isUp(before) && isUp(triggers.selected)) triggers.trigger();
}

void UnoAdcTriggers::trigger()
{
    const uint8_t control = avr->data[ADCSRA];
    if ((control & ADATE) && (control & ADEN) && clocks.runs(UnoClocks::ADC))
        avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_IN_TRIGGER), 1);
}
