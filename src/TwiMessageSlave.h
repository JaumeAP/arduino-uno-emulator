// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include <avr_twi.h>
#include <sim_irq.h>

// The device on the other side of the lines that speaks by simavr's messages,
// while the chip is its master: it hears them whole, and pulls SDA as its own
// pins would.
struct TwiMessageSlave
{
    avr_irq_t *out; // where it hears them: TWI_IRQ_OUTPUT

    bool pulls;                // SDA low
    bool talks, acks, sends;   // in a transfer; what it answered; a byte of its own
    uint8_t data, address;

    void addressed(uint8_t byte)
    {
        address = byte;
        talks = true;
        acks = false;
        tell(TWI_COND_START, 0);
        pulls = acks;
    }
    void written(uint8_t byte)
    {
        if (!talks) return;
        acks = false;
        tell(TWI_COND_WRITE, byte);
        pulls = acks;
    }
    // The master is about to read a byte, and will acknowledge it or not.
    void read(bool acknowledged)
    {
        if (!talks) return;
        data = 0xFF;
        tell(acknowledged ? TWI_COND_READ | TWI_COND_ACK : TWI_COND_READ, 0);
        sends = true;
    }
    void putBit(int bits)
    {
        if (sends) pulls = bits < 8 && !(data & (0x80 >> bits));
    }
    void stopped()
    {
        if (talks) tell(TWI_COND_STOP, 1);
        talks = acks = sends = pulls = false;
    }
    void reset() { talks = acks = sends = pulls = false; }
    // What it says back.
    void hear(uint32_t value)
    {
        avr_twi_msg_irq_t message;
        message.u.v = value;
        if (message.u.twi.msg & TWI_COND_ACK) acks = message.u.twi.data & 1;
        if (message.u.twi.msg & TWI_COND_READ) data = message.u.twi.data;
    }

private:
    void tell(uint8_t message, uint8_t byte) const
    {
        avr_raise_irq(out, avr_twi_irq_msg(message, address, byte));
    }
};
