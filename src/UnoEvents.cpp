// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEvents.h"

#include <algorithm>
#include <cmath>

#include <sim_cycle_timers.h>

void UnoEvents::reschedule()
{
    for (Scheduled &scheduled : events)
        if (&scheduled != calling) schedule(scheduled);
}

void UnoEvents::at(double time, Event event)
{
    events.remove_if([](const Scheduled &scheduled) { return !scheduled.event; });
    events.push_back({this, std::move(event), time});
    schedule(events.back());
}

void UnoEvents::schedule(Scheduled &scheduled)
{
    if (!scheduled.event) return;
    const avr_cycle_count_t cycle = (avr_cycle_count_t)llround(clock.cycles(scheduled.next));
    avr_cycle_timer_register(avr, cycle > avr->cycle ? cycle - avr->cycle : 1, onEvent, &scheduled);
}

avr_cycle_count_t UnoEvents::onEvent(avr_t *, avr_cycle_count_t when, void *param)
{
    Scheduled &scheduled = *(Scheduled *)param;
    const UnoClock &clock = scheduled.owner->clock;
    scheduled.owner->calling = &scheduled;
    scheduled.next = scheduled.event(clock.seconds(when));
    scheduled.owner->calling = nullptr;
    if (scheduled.next < 0)
    {
        scheduled.event = nullptr;
        return 0;
    }
    return std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(clock.cycles(scheduled.next)));
}
