// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

#include "UnoClock.h"
#include "UnoEvents.h"

// What simavr leaves out of the chip as a whole: the clock prescaler (CLKPR),
// MCUCR (the pull-ups off and the interrupt vectors in the boot section) and
// the digital inputs that DIDR0 and DIDR1 turn off.
class UnoSystem
{
public:
    UnoSystem(UnoClock &clock, UnoEvents &events) : clock(clock), events(events) {}
    UnoSystem(const UnoSystem &) = delete;
    UnoSystem &operator=(const UnoSystem &) = delete;

    // After UnoRegisters.
    void attach(avr_t *chip);
    // simavr has reset the chip.
    void restart();
    // How far the clock of the board is from 16 MHz.
    void setClockError(double ppm);

private:
    struct Input
    {
        avr_io_read_t read;
        void *param;
        avr_io_addr_t disable; // DIDR0 or DIDR1
        uint8_t mask;          // the pins that it has a bit for
        int shift;             // of the first of them in the port
    };
    void setClock(double ppm, int divisor);
    void refreshPorts();
    static void onPrescaler(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param);
    static void onControl(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param);
    static uint8_t onInput(avr_t *avr, avr_io_addr_t address, void *param);
    static avr_cycle_count_t endPrescalerChange(avr_t *avr, avr_cycle_count_t when, void *param);
    static avr_cycle_count_t endVectorChange(avr_t *avr, avr_cycle_count_t when, void *param);

    UnoClock &clock;
    UnoEvents &events;
    avr_t *avr = nullptr;
    double ppm = 0;
    int divisor = 1;
    Input inputs[2] = {};
};
