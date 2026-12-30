// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// The shift register of an SPI, as the SPI of the chip and as its serial port
// in SPI master mode: a byte goes out while another one comes in.
struct SpiShifter
{
    uint8_t out, in;
    int bits; // how many have come in
    int half; // of the 16 halves of the clock, as a master

    void start() { in = 0, bits = half = 0; }
    int place(bool lsbFirst) const { return lsbFirst ? bits : 7 - bits; }
    bool nextOut(bool lsbFirst) const { return (out >> place(lsbFirst)) & 1; }
    void take(bool level, bool lsbFirst) { in |= level << place(lsbFirst), bits++; }
    bool done() const { return bits == 8; }

    // The edge that ends this half, as a master: `leading` if it leaves the
    // idle level. With CPHA clear that one takes a bit and the other one puts
    // out the next; with CPHA set, the other way round.
    bool leading() const { return half % 2 == 0; }
    bool takes(bool cpha) const { return leading() != cpha; }
};
