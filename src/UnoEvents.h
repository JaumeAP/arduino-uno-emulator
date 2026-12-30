// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <list>

#include <sim_avr.h>

#include "UnoClock.h"

// Calls at a given time of the board.
class UnoEvents
{
public:
    // It is given the time, and returns the time of its next call, or a
    // negative number not to be called again.
    using Event = std::function<double(double now)>;

    explicit UnoEvents(const UnoClock &boardClock) : clock(boardClock) {}
    UnoEvents(const UnoEvents &) = delete;
    UnoEvents &operator=(const UnoEvents &) = delete;

    void attach(avr_t *chip) { avr = chip; }
    // After a restart, where simavr forgets the events, or a change of the
    // clock, which moves them.
    void reschedule();
    void at(double time, Event event);

private:
    struct Scheduled
    {
        UnoEvents *owner;
        Event event;
        double next;
    };

    static avr_cycle_count_t onEvent(avr_t *, avr_cycle_count_t when, void *param);
    void schedule(Scheduled &scheduled);

    // The one that is being called: simavr takes its next time from the return.
    Scheduled *calling = nullptr;

    const UnoClock &clock;
    avr_t *avr = nullptr;
    std::list<Scheduled> events;
};
