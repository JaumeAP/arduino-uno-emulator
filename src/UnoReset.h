// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

#include <sim_avr.h>

// Why the chip is to be reset, until when it stays in reset, and how often the
// program has started. The supply is part of it, as it holds the reset.
class UnoReset
{
public:
    // The bits of MCUSR
    static constexpr uint8_t POWER_ON = 1, EXTERNAL = 2, BROWN_OUT = 4, WATCHDOG = 8;

    // The reset button.
    void press()
    {
        causes |= EXTERNAL;
        asked = true;
    }
    void setSupply(double volts)
    {
        if (volts < POWER_ON_VOLTS) forgot = true;
        const bool wasOff = unpowered;
        unpowered = volts < BROWN_OUT_VOLTS + (wasOff ? HYSTERESIS : 0);
        // Reset when it goes, to let the pins go, and when it is back, for the
        // time that a reset lasts.
        if (unpowered && !wasOff) causes |= BROWN_OUT;
        if (unpowered != wasOff) asked = true;
    }

    // A reset is to be done before the program goes on.
    bool due() const { return asked; }
    struct Cause
    {
        uint8_t mcusr; // as the program finds it
        bool ramLost;
    };
    // Of the one that is due, with what MCUSR had.
    Cause take(uint8_t mcusr)
    {
        const Cause cause = {forgot ? POWER_ON : (uint8_t)(mcusr | causes), forgot};
        causes = 0;
        asked = forgot = false;
        return cause;
    }
    // The chip has been reset, and its program starts at that cycle.
    void done(avr_cycle_count_t at)
    {
        startsAt = at;
        atStart = false;
    }

    // Not running: without supply, or still in reset.
    bool holds(avr_cycle_count_t cycle) const { return unpowered || cycle < startsAt; }
    // How far it can be taken for granted that it goes on so, up to `limit`.
    avr_cycle_count_t heldUntil(avr_cycle_count_t limit) const
    {
        return unpowered ? limit : std::min(limit, startsAt);
    }

    // To be told before each instruction whether it is the one where the program
    // starts: true if it has just come there, also by a jump.
    bool starting(bool atResetAddress)
    {
        const bool starts = atResetAddress && !atStart;
        atStart = atResetAddress;
        count += starts;
        return starts;
    }
    int starts() const { return count; }

private:
    // What the fuses of the UNO choose: the voltage below which the chip stops.
    static constexpr double BROWN_OUT_VOLTS = 2.7, HYSTERESIS = 0.05;
    // The RAM forgets, and the next start is a power-on.
    static constexpr double POWER_ON_VOLTS = 1.1;

    uint8_t causes = 0;
    bool asked = false, unpowered = false, forgot = false, atStart = false;
    avr_cycle_count_t startsAt = 0; // the end of the last reset
    int count = 0;
};
