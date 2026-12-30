// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "SimavrStep.h"

#include "Atmega328p.h"

using namespace m328p;

Step step(avr_t *avr)
{
    const avr_cycle_count_t before = avr->cycle;
    const uint8_t mcusr = avr->data[MCUSR];
    int state = avr_run(avr);
    // simavr sets its clock back to zero in a restart.
    if (avr->cycle < before) return {Step::RESET, before, mcusr};
    // It takes a sleep with the interrupts off for the end, but SLEEP does
    // nothing unless SMCR allows it, and the watchdog can still reset the chip.
    if (state == cpu_Done && (!(avr->data[SMCR] & SE) || (avr->data[WDTCSR] & WDE)))
        state = avr->state = cpu_Sleeping;
    // simavr has already slept a while: that is for UnoSleep to do.
    if (state == cpu_Sleeping) avr->cycle = before + 1;
    const bool over = state == cpu_Done || state == cpu_Crashed || state == cpu_Stopped;
    return {over ? Step::STOPPED : Step::RAN, before, mcusr};
}
