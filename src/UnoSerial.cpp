// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoSerial.h"

#include <algorithm>
#include <cmath>

#include <sim_cycle_timers.h>
#include <sim_io.h>

// ATmega328P data space
static constexpr avr_io_addr_t UCSR0A = 0xC0, UCSR0B = 0xC1, UCSR0C = 0xC2, UBRR0L = 0xC4;
static constexpr int RXEN = 4, FROM_CHIP = 1; // the pin it listens to
// A program that has just switched the port on may still be setting its rate.
static constexpr avr_cycle_count_t SETTLING = 1600;

void UnoSerial::attach(avr_t *chip)
{
    avr = chip;
    avr_irq_register_notify(avr_iomem_getirq(avr, UCSR0B, nullptr, RXEN), onEnable, this);
    pins.setSerial(true);
    pins.set(FROM_CHIP, true); // the USB chip pulls it up
    pins.watch(FROM_CHIP, [this](bool high) {
        if (!high) startBit();
    });
}

void UnoSerial::restart()
{
    avr_cycle_timer_cancel(avr, onBit, this);
    avr_cycle_timer_cancel(avr, onSample, this);
    toSend.clear();
    sending = receiving = false;
    bits = 0;
    pins.setSerial(true);
}


void UnoSerial::onEnable(avr_irq_t *, uint32_t enabled, void *param)
{
    if (enabled) ((UnoSerial *)param)->begin(SETTLING);
}

void UnoSerial::send(const std::string &bytes)
{
    toSend.insert(toSend.end(), bytes.begin(), bytes.end());
    begin(1);
}

void UnoSerial::begin(avr_cycle_count_t delay)
{
    if (sending || toSend.empty() || !listening()) return;
    sending = true;
    bitStart = (double)(avr->cycle + delay);
    avr_cycle_timer_register(avr, delay, onBit, this);
}

// In the format of the program. False if there is nothing left to send.
bool UnoSerial::nextFrame()
{
    if (toSend.empty() || !listening()) return false;
    frame = format().frame(toSend.front(), bits);
    toSend.pop_front();
    return true;
}

avr_cycle_count_t UnoSerial::onBit(avr_t *, avr_cycle_count_t when, void *param)
{
    UnoSerial &serial = *(UnoSerial *)param;
    if (!serial.bits && !serial.nextFrame())
    {
        serial.sending = false;
        return 0;
    }
    const bool level = serial.frame & 1;
    serial.frame >>= 1;
    serial.bits--;
    serial.bitStart += serial.bitCycles();
    serial.pins.setSerial(level);
    return std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(serial.bitStart));
}

double UnoSerial::bitCycles() const { return clock.rate() / (rate > 0 ? rate : baudRate()); }

// With a rate of its own it is a computer, which sends whenever it likes; with
// that of the program, it waits until the program listens.
bool UnoSerial::listening() const { return rate > 0 || ((avr->data[UCSR0B] >> RXEN) & 1); }

// -------------------------
// FROM THE CHIP
// -------------------------

void UnoSerial::startBit()
{
    if (receiving) return;
    receiving = true;
    sampled = -1; // the start bit
    value = 0;
    sampleStep = bitCycles();
    sampleTime = (double)avr->cycle + sampleStep / 2;
    avr_cycle_timer_register(avr, (avr_cycle_count_t)(sampleStep / 2), onSample, this);
}

// Looks at the middle of each bit. A byte with a bad stop bit is passed on too.
avr_cycle_count_t UnoSerial::onSample(avr_t *, avr_cycle_count_t when, void *param)
{
    UnoSerial &serial = *(UnoSerial *)param;
    const UartFormat format = serial.format();
    const int size = format.dataBits();
    const bool level = serial.pins.level(FROM_CHIP);
    if (serial.sampled < 0 && level) // only noise
    {
        serial.receiving = false;
        return 0;
    }
    if (serial.sampled >= 0 && serial.sampled < size) serial.value |= level << serial.sampled;
    if (++serial.sampled < size + (format.parity() ? 2 : 1))
    {
        serial.sampleTime += serial.sampleStep;
        return std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(serial.sampleTime));
    }
    serial.receiving = false;
    if (serial.received) serial.received((uint8_t)serial.value);
    return 0;
}

UartFormat UnoSerial::format() const
{
    const uint16_t divider = avr->data[UBRR0L] | (avr->data[UBRR0L + 1] & 0x0F) << 8;
    return {avr->data[UCSR0A], avr->data[UCSR0B], avr->data[UCSR0C], divider};
}

double UnoSerial::baudRate() const { return clock.rate() / format().bitCycles(); }
