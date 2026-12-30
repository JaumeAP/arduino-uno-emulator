// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sim_avr.h>

// The bits of the registers that a program cannot write: reserved ones, which
// read as 0, and the two read-only registers of the ADC. simavr stores whatever
// is written.
class UnoRegisters
{
public:
    UnoRegisters() = default;
    UnoRegisters(const UnoRegisters &) = delete;
    UnoRegisters &operator=(const UnoRegisters &) = delete;

    // Once every part of the chip has registered its writes.
    void attach(avr_t *chip);

    struct Register
    {
        uint8_t address, writable;
    };

private:
    struct Guard
    {
        avr_io_write_t write; // of the part, or null for a register that is only stored
        void *param;
        uint8_t writable;
    };
    static void onWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param);

    static constexpr int COUNT = 32;
    static const Register REGISTERS[COUNT];
    Guard guards[COUNT] = {};
};
