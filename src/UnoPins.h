// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <functional>
#include <list>

#include <sim_avr.h>

// The pins of the board and what is wired to them.
class UnoPins
{
public:
    UnoPins() { driven.fill(-1); }
    UnoPins(const UnoPins &) = delete;
    UnoPins &operator=(const UnoPins &) = delete;

    void attach(avr_t *chip) { avr = chip; }
    // Drives again the pins that a restart cleared.
    void restart();

    void set(int pin, bool high);
    bool level(int pin) const;
    bool isOutput(int pin) const;
    bool hasPullUp(int pin) const;
    void watch(int pin, std::function<void(bool high)> callback);
    void setAnalog(int input, double volts);

private:
    struct Watch
    {
        std::function<void(bool)> callback;
    };

    avr_irq_t *irq(int pin) const;

    avr_t *avr = nullptr;
    std::list<Watch> watches;
    std::array<int8_t, 20> driven;
};
