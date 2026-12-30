// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

// The three timers of the ATmega328P, tick by tick as its datasheet tells:
// they take the place of simavr's avr_timer.c, which has no phase correct PWM.
// simavr makes them itself, by calling avr_timer_init().

// Stops the clock of the timers when the chip goes into a deep sleep, and lets
// it go on from the same place. Timer2 can be left running.
void stopTimers(avr_t *avr, bool keepTimer2);
void resumeTimers(avr_t *avr);
