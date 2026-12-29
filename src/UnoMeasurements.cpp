// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoMeasurements.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "UnoClock.h"

static constexpr uint16_t RAM_START = 0x100, RAM_END = 0x8FF;
static constexpr uint8_t UNTOUCHED = 0xC5;

void UnoMeasurements::attach(avr_t *chip)
{
    avr = chip;
    memset(avr->data + RAM_START, UNTOUCHED, RAM_END - RAM_START + 1);
}

int UnoMeasurements::untouchedRam() const
{
    int longest = 0, run = 0;
    for (int address = RAM_START; address <= RAM_END; address++)
    {
        run = avr->data[address] == UNTOUCHED ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    return longest;
}

void UnoMeasurements::watch()
{
    const bool nowOff = !avr->sreg[S_I];
    if (nowOff && !off) offSince = avr->cycle;
    if (!nowOff && off && measuringOff)
        longestOffUs = std::max(longestOffUs, (double)(avr->cycle - offSince) / (UNO_CPU_HZ / 1e6));
    off = nowOff;
}
