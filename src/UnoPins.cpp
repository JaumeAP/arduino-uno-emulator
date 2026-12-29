// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoPins.h"

#include <cmath>
#include <cstdint>
#include <stdexcept>

#include <avr_adc.h>
#include <avr_ioport.h>

struct PinPlace
{
    char port;
    int bit;
    uint16_t pin, ddr, output; // the addresses of its registers
};

static PinPlace placeOf(int pin)
{
    if (pin < 0 || pin > 19) throw std::out_of_range("the UNO has pins 0 to 19");
    if (pin < 8) return {'D', pin, 0x29, 0x2A, 0x2B};
    if (pin < 14) return {'B', pin - 8, 0x23, 0x24, 0x25};
    return {'C', pin - 14, 0x26, 0x27, 0x28};
}

void UnoPins::restart()
{
    // The restart cleared the pins, and simavr ignores a level it believes is
    // already there.
    for (int pin = 0; pin < (int)driven.size(); pin++)
        if (driven[pin] >= 0 && level(pin) != (bool)driven[pin])
        {
            avr_raise_irq(irq(pin), !driven[pin]);
            avr_raise_irq(irq(pin), driven[pin]);
        }
}

avr_irq_t *UnoPins::irq(int pin) const
{
    const PinPlace place = placeOf(pin);
    return avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ(place.port), place.bit);
}

void UnoPins::set(int pin, bool high)
{
    const PinPlace place = placeOf(pin);
    driven[pin] = high;

    // So that a pull-up switched on does not move it.
    avr_ioport_external_t external = {};
    external.name = place.port;
    const int first = pin - place.bit;
    for (int bit = 0; bit < 8 && first + bit < (int)driven.size(); bit++)
        if (driven[first + bit] >= 0 && placeOf(first + bit).port == place.port)
        {
            external.mask |= 1 << bit;
            external.value |= driven[first + bit] << bit;
        }
    avr_ioctl(avr, AVR_IOCTL_IOPORT_SET_EXTERNAL(place.port), &external);
    avr_raise_irq(irq(pin), high);
}

bool UnoPins::level(int pin) const
{
    const PinPlace place = placeOf(pin);
    return (avr->data[isOutput(pin) ? place.output : place.pin] >> place.bit) & 1;
}

bool UnoPins::isOutput(int pin) const
{
    const PinPlace place = placeOf(pin);
    return (avr->data[place.ddr] >> place.bit) & 1;
}

bool UnoPins::hasPullUp(int pin) const
{
    const PinPlace place = placeOf(pin);
    return !isOutput(pin) && ((avr->data[place.output] >> place.bit) & 1);
}

void UnoPins::watch(int pin, std::function<void(bool)> callback)
{
    watches.push_back({std::move(callback)});
    avr_irq_register_notify(
        irq(pin),
        [](avr_irq_t *, uint32_t value, void *param) { ((Watch *)param)->callback(value & 0xFF); },
        &watches.back());
}

void UnoPins::setAnalog(int input, double volts)
{
    if (input < 0 || input > 5) throw std::out_of_range("the UNO has analog inputs 0 to 5");
    avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + input), (uint32_t)lround(volts * 1000));
}
