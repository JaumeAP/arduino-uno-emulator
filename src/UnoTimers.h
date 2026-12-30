// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

// The three timers of the ATmega328P, tick by tick as its datasheet tells:
// they take the place of simavr's avr_timer.c, which has no phase correct PWM.
// simavr makes them itself, by calling avr_timer_init().

// Stops the clock of the timers when the chip goes into a deep sleep, and lets
// it go on from the same place.
void stopTimers(avr_t *avr);
void resumeTimers(avr_t *avr);

// avr_terminate(), and the timers, which are not simavr's.
void endChip(avr_t *avr);
