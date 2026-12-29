// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEvents.h"

#include <algorithm>
#include <cmath>

#include <sim_cycle_timers.h>

#include "UnoClock.h"

void UnoEvents::restart()
{
    for (Scheduled &scheduled : events) schedule(scheduled);
}

void UnoEvents::at(double time, Event event)
{
    events.remove_if([](const Scheduled &scheduled) { return !scheduled.event; });
    events.push_back({std::move(event), (avr_cycle_count_t)(time * UNO_CPU_HZ)});
    schedule(events.back());
}

void UnoEvents::schedule(Scheduled &scheduled)
{
    if (!scheduled.event) return;
    const avr_cycle_count_t wait = scheduled.next > avr->cycle ? scheduled.next - avr->cycle : 1;
    avr_cycle_timer_register(avr, wait, onEvent, &scheduled);
}

avr_cycle_count_t UnoEvents::onEvent(avr_t *, avr_cycle_count_t when, void *param)
{
    Scheduled &scheduled = *(Scheduled *)param;
    const double next = scheduled.event((double)when / UNO_CPU_HZ);
    if (next < 0)
    {
        scheduled.event = nullptr;
        return 0;
    }
    scheduled.next = std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(next * UNO_CPU_HZ));
    return scheduled.next;
}
