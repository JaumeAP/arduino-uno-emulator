// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// What the registers of the serial port of the ATmega328P say of a frame and of
// how long its bits are: for the chip and for the computer at the other end.
struct UartFormat
{
    // The bits of UCSR0A, UCSR0B and UCSR0C that it looks at
    static constexpr uint8_t U2X = 1 << 1, UCSZ2 = 1 << 2, USBS = 1 << 3, UPM0 = 1 << 4, UPM1 = 1 << 5;

    uint8_t a, b, c;
    uint16_t ubrr;

    bool synchronous() const { return (c >> 6) == 1; }
    bool spiMaster() const { return (c >> 6) == 3; }
    int dataBits() const { return b & UCSZ2 ? 9 : 5 + ((c >> 1) & 3); }
    bool parity() const { return c & UPM1; }
    bool parityOf(uint32_t bits) const
    {
        bool odd = c & UPM0;
        for (; bits; bits &= bits - 1) odd = !odd;
        return odd;
    }
    int stopBits() const { return c & USBS ? 2 : 1; }

    // The receiver looks this many times at each bit, one every sampleCycles().
    int samples() const { return a & U2X ? 8 : 16; }
    uint32_t sampleCycles() const { return 1 + ubrr; }
    // With a clock on XCK a bit is two of those, whatever U2X says.
    uint32_t bitCycles() const { return (synchronous() || spiMaster() ? 2 : samples()) * sampleCycles(); }

    // The bits of an asynchronous or synchronous frame, the start bit first.
    uint32_t frame(uint32_t data, int &length) const
    {
        data &= (1u << dataBits()) - 1;
        uint32_t bits = data << 1;
        length = 1 + dataBits();
        if (parity()) bits |= (uint32_t)parityOf(data) << length++;
        for (int stops = stopBits(); stops > 0; stops--) bits |= 1u << length++;
        return bits;
    }
};
