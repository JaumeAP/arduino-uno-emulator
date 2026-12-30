// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoPins.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include <avr_acomp.h>
#include <avr_adc.h>
#include "Atmega328p.h"
#include "UnoParts.h"

static constexpr int PINS = 20, FIRST_ANALOG = 14, ANALOG_INPUTS = 6, SERIAL_INPUT = 0;
static constexpr int COMPARATOR_PINS[2] = {6, 7}; // AIN0 and AIN1

UnoPins::UnoPins() { wired.fill(0); }

void UnoPins::attach(avr_t *chip)
{
    avr = chip;
    ports = {portOf(avr, 'D'), portOf(avr, 'B'), portOf(avr, 'C')};
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_OUT_TRIGGER), onConversion, this);
    // The comparator also sees what the program does with its pins.
    for (int pin = 0; pin < PINS; pin++)
        if (readByComparator(pin))
        {
            const Place place = placeOf(pin);
            avr_irq_register_notify(place.port->io.irq + place.bit, onComparatorPin, this);
        }
}

bool UnoPins::readByComparator(int pin)
{
    return pin == COMPARATOR_PINS[0] || pin == COMPARATOR_PINS[1] || pin >= FIRST_ANALOG;
}

void UnoPins::onComparatorPin(avr_irq_t *, uint32_t, void *param)
{
    UnoPins &pins = *(UnoPins *)param;
    for (int pin = 0; pin < PINS; pin++)
        if (readByComparator(pin)) pins.tellComparator(pin);
}

UnoPins::Place UnoPins::placeOf(int pin) const
{
    if (pin < 0 || pin >= PINS) throw std::out_of_range("the UNO has pins 0 to 19");
    if (pin < 8) return {ports[0], pin};
    if (pin < FIRST_ANALOG) return {ports[1], pin - 8};
    return {ports[2], pin - FIRST_ANALOG};
}

void UnoPins::restart()
{
    // The restart cleared the pins, and simavr ignores a level it believes is
    // already there.
    refreshing = true;
    for (int pin = 0; pin < PINS; pin++)
        if (driven[pin] && level(pin) != high[pin])
        {
            const Place place = placeOf(pin);
            avr_raise_irq(place.port->io.irq + place.bit, !high[pin]);
            avr_raise_irq(place.port->io.irq + place.bit, high[pin]);
        }
    refreshing = false;
    for (int pin = 0; pin < PINS; pin++)
        if (readByComparator(pin)) tellComparator(pin);
    for (Watch &watch : watches) watch.look();
}

void UnoPins::setSupply(double volts)
{
    supply = volts;
    for (int pin = 0; pin < PINS; pin++)
        if (driven[pin]) wire(pin, wired[pin]);
}

// -------------------------
// WHAT IS WIRED
// -------------------------

void UnoPins::set(int pin, bool toSupply) { setVoltage(pin, toSupply ? std::numeric_limits<double>::infinity() : 0); }

void UnoPins::setVoltage(int pin, double volts)
{
    if (pin == SERIAL_INPUT) serialTaken = true;
    wire(pin, volts);
}

void UnoPins::setSerial(bool toSupply)
{
    if (!serialTaken) wire(SERIAL_INPUT, toSupply ? std::numeric_limits<double>::infinity() : 0);
}

// The input has hysteresis: between its two thresholds it stays as it was.
void UnoPins::wire(int pin, double volts)
{
    const bool before = level(pin); // and is there such a pin
    wired[pin] = volts;
    const bool nowHigh =
        supply > 0 && (volts >= 0.6 * supply || (volts > 0.3 * supply && (driven[pin] ? high[pin] : before)));
    drive(pin, nowHigh);
    tellComparator(pin);
}

void UnoPins::drive(int pin, bool nowHigh)
{
    const Place place = placeOf(pin);
    driven[pin] = true;
    high[pin] = nowHigh;

    // So that a pull-up switched on does not move it.
    avr_ioport_external_t external = {};
    external.name = place.port->name;
    const int first = pin - place.bit;
    for (int bit = 0; bit < 8 && first + bit < PINS; bit++)
        if (driven[first + bit] && placeOf(first + bit).port == place.port)
        {
            external.mask |= 1 << bit;
            external.value |= high[first + bit] << bit;
        }
    avr_ioctl(avr, AVR_IOCTL_IOPORT_SET_EXTERNAL(place.port->name), &external);
    // An output is stronger; the pin takes this when it is an input again.
    if (!isOutput(pin)) avr_raise_irq(place.port->io.irq + place.bit, nowHigh);
}

// -------------------------
// VOLTAGES
// -------------------------

double UnoPins::millivolts(int pin) const
{
    double volts = 0;
    if (isOutput(pin)) volts = level(pin) ? supply : 0;
    else if (driven[pin]) volts = std::min(wired[pin], supply);
    else if (hasPullUp(pin)) volts = supply;
    return volts * 1000;
}

void UnoPins::onConversion(avr_irq_t *, uint32_t, void *param)
{
    const UnoPins &pins = *(UnoPins *)param;
    for (int input = 0; input < ANALOG_INPUTS; input++)
        avr_raise_irq(avr_io_getirq(pins.avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + input),
                      (uint32_t)lround(std::max(0.0, pins.millivolts(FIRST_ANALOG + input))));
}

void UnoPins::tellComparator(int pin)
{
    int input;
    if (pin == COMPARATOR_PINS[0]) input = ACOMP_IRQ_AIN0;
    else if (pin == COMPARATOR_PINS[1]) input = ACOMP_IRQ_AIN1;
    else if (pin >= FIRST_ANALOG) input = ACOMP_IRQ_ADC0 + pin - FIRST_ANALOG;
    else return;
    avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ACOMP_GETIRQ, input),
                  (uint32_t)lround(std::max(0.0, millivolts(pin))));
}

// -------------------------
// WHAT THE CHIP DOES
// -------------------------

bool UnoPins::level(int pin) const
{
    const Place place = placeOf(pin);
    return avr_ioport_level(place.port, place.bit);
}

bool UnoPins::isOutput(int pin) const
{
    const Place place = placeOf(pin);
    return (avr_ioport_ddr(place.port) >> place.bit) & 1;
}

bool UnoPins::hasPullUp(int pin) const
{
    const Place place = placeOf(pin);
    const bool off = avr->data[m328p::MCUCR] & 0x10; // PUD
    return !off && !isOutput(pin) && ((avr->data[place.port->r_port] >> place.bit) & 1);
}

void UnoPins::Watch::look()
{
    const bool now = pins->level(pin);
    if (pins->refreshing || now == last) return;
    last = now;
    callback(now);
}

void UnoPins::watch(int pin, std::function<void(bool)> callback)
{
    const Place place = placeOf(pin);
    watches.push_back({this, pin, level(pin), std::move(callback)});
    avr_irq_register_notify(
        place.port->io.irq + place.bit, [](avr_irq_t *, uint32_t, void *param) { ((Watch *)param)->look(); },
        &watches.back());
}
