// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <functional>
#include <list>

#include <avr_ioport.h>
#include <sim_avr.h>

// The pins of the board and what is wired to them.
class UnoPins
{
public:
    UnoPins();
    UnoPins(const UnoPins &) = delete;
    UnoPins &operator=(const UnoPins &) = delete;

    void attach(avr_t *chip);
    // Drives again the pins that a restart cleared.
    void restart();
    // What a pin wired to 5 V, or an output, has.
    void setSupply(double volts);

    void set(int pin, bool high);
    void setVoltage(int pin, double volts);
    // What the USB chip puts on pin 0. It goes through 1 k: anything else wired
    // there is stronger.
    void setSerial(bool high);
    bool level(int pin) const;
    bool isOutput(int pin) const;
    bool hasPullUp(int pin) const;
    void watch(int pin, std::function<void(bool high)> callback);

private:
    struct Place
    {
        const avr_ioport_t *port;
        int bit;
    };
    struct Watch
    {
        const UnoPins *pins;
        int pin;
        bool last;
        std::function<void(bool)> callback;

        void look();
    };

    Place placeOf(int pin) const;
    void wire(int pin, double volts);
    void drive(int pin, bool high);
    void tellComparator(int pin);
    double millivolts(int pin) const;
    static bool readByComparator(int pin);
    static void onComparatorPin(avr_irq_t *irq, uint32_t value, void *param);
    static void onConversion(avr_irq_t *, uint32_t value, void *param);

    avr_t *avr = nullptr;
    std::array<avr_ioport_t *, 3> ports = {}; // D, B and C, as the pins go
    std::list<Watch> watches;
    std::array<double, 20> wired; // volts; infinite for the supply, whatever it is
    std::array<bool, 20> driven = {}, high = {};
    double supply = 5;
    bool serialTaken = false;
    bool refreshing = false; // the wired levels are being given to simavr again
};
