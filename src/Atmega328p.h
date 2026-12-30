// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// Facts of the ATmega328P that more than one file needs. What only one part
// uses stays in that part.
namespace m328p
{
// Addresses in the data space
constexpr uint16_t SPCR = 0x4C, SMCR = 0x53, MCUSR = 0x54, MCUCR = 0x55, WDTCSR = 0x60, CLKPR = 0x61, PRR = 0x64,
                   ADCSRA = 0x7A, ADCSRB = 0x7B, DIDR0 = 0x7E, DIDR1 = 0x7F;
constexpr uint16_t RAM_START = 0x100, RAM_END = 0x8FF;

constexpr uint8_t SE = 1 << 0;                                              // of SMCR
constexpr uint8_t WDE = 1 << 3;                                             // of WDTCSR
constexpr uint8_t MSTR = 1 << 4, SPE = 1 << 6;                              // of SPCR
constexpr uint8_t ADIF = 1 << 4, ADATE = 1 << 5, ADSC = 1 << 6, ADEN = 1 << 7; // of ADCSRA
// of PRR
constexpr uint8_t PRADC = 1 << 0, PRUSART0 = 1 << 1, PRSPI = 1 << 2, PRTIM1 = 1 << 3, PRTIM0 = 1 << 5,
                  PRTIM2 = 1 << 6, PRTWI = 1 << 7;
} // namespace m328p
