// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// The clock of the board as it is meant to be.
static constexpr uint32_t UNO_CPU_HZ = 16000000;

// The clock as it is: that of a real board is a ceramic resonator, some tenths
// of a percent away. It turns cycles into seconds since power-on, and back.
class UnoClock
{
public:
    double rate() const { return hz; }
    // From that cycle on.
    void setRate(uint64_t cycle, double newHz)
    {
        startSeconds = seconds(cycle);
        startCycle = cycle;
        hz = newHz;
    }

    double seconds(uint64_t cycle) const { return startSeconds + ((double)cycle - (double)startCycle) / hz; }
    // 0 for a time before power-on.
    double cycles(double seconds) const
    {
        const double cycle = (double)startCycle + (seconds - startSeconds) * hz;
        return cycle > 0 ? cycle : 0;
    }

private:
    double hz = UNO_CPU_HZ, startSeconds = 0;
    uint64_t startCycle = 0;
};
