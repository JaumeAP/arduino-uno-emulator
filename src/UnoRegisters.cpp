// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoRegisters.h"

#include <sim_io.h>

#include "Atmega328p.h"

// The "Register Summary" of the data sheet. The strobes, such as FOC0A, are
// writable: the parts take them and leave them at 0.
const UnoRegisters::Register UnoRegisters::REGISTERS[COUNT] = {
    {0x26, 0x7F}, {0x27, 0x7F}, {0x28, 0x7F},               // PINC, DDRC, PORTC
    {0x3D, 0x03}, {0x3F, 0x3F}, {0x42, 0x03}, {0x43, 0x83}, // EIMSK, EECR, EEARH, GTCCR
    {0x44, 0xF3}, {0x45, 0xCF},                             // TCCR0A, TCCR0B
    {0x53, 0x0F}, {0x54, 0x0F}, {0x55, 0x73},               // SMCR, MCUSR, MCUCR
    {0x61, 0x8F}, {0x64, 0xEF}, {0x68, 0x07}, {0x69, 0x0F}, // CLKPR, PRR, PCICR, EICRA
    {0x6C, 0x7F}, {0x6E, 0x07}, {0x6F, 0x27}, {0x70, 0x07}, // PCMSK1, TIMSK0, 1, 2
    {0x78, 0x00}, {0x79, 0x00}, {0x7B, 0x47}, {0x7C, 0xEF}, // ADCL, ADCH, ADCSRB, ADMUX
    {0x7E, 0x3F}, {0x7F, 0x03}, {0x80, 0xF3}, {0x81, 0xDF}, // DIDR0, DIDR1, TCCR1A, B
    {0x82, 0xC0}, {0xB0, 0xF3}, {0xB1, 0xCF}, {0xB6, 0x60}, // TCCR1C, TCCR2A, B, ASSR
    {0xBD, 0xFE}, {0xC5, 0x0F},                             // TWAMR, UBRR0H
};

void UnoRegisters::onWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    const Guard &guard = *(const Guard *)param;
    if (!guard.writable) return;
    value &= guard.writable;
    // A flag of MCUSR is cleared by writing 0, and writing 1 does not set it.
    if (address == m328p::MCUSR) value &= avr->data[address];
    if (guard.write)
        guard.write(avr, address, value, guard.param);
    else
        avr_core_watch_write(avr, address, value);
}

void UnoRegisters::attach(avr_t *avr)
{
    for (int i = 0; i < COUNT; i++)
    {
        auto &write = avr->io[AVR_DATA_TO_IO(REGISTERS[i].address)].w;
        guards[i] = {write.c, write.param, REGISTERS[i].writable};
        write.c = onWrite;
        write.param = &guards[i];
    }
}
