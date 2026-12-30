// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoSerial.h"

#include <algorithm>
#include <cmath>

#include <avr_uart.h>
#include <sim_cycle_timers.h>
#include <sim_io.h>

// ATmega328P data space
static constexpr avr_io_addr_t UCSR0A = 0xC0, UCSR0B = 0xC1, UCSR0C = 0xC2, UBRR0L = 0xC4;
static constexpr int RXEN = 4;
// A program that has just switched the port on may still be setting its rate.
static constexpr avr_cycle_count_t SETTLING = 1600;

void UnoSerial::attach(avr_t *chip)
{
    avr = chip;
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT), onOutput, this);
    avr_irq_register_notify(avr_iomem_getirq(avr, UCSR0B, nullptr, RXEN), onEnable, this);
    pins.setSerial(true);
}

void UnoSerial::restart()
{
    avr_cycle_timer_cancel(avr, onBit, this);
    toSend.clear();
    sending = false;
    bits = 0;
    pins.setSerial(true);
}

void UnoSerial::onOutput(avr_irq_t *, uint32_t value, void *param)
{
    UnoSerial &serial = *(UnoSerial *)param;
    if (serial.received) serial.received((uint8_t)value);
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
    if (sending || toSend.empty() || !((avr->data[UCSR0B] >> RXEN) & 1)) return;
    sending = true;
    bitStart = (double)(avr->cycle + delay);
    avr_cycle_timer_register(avr, delay, onBit, this);
}

// In the format of the program. False if there is nothing left to send.
bool UnoSerial::nextFrame()
{
    if (toSend.empty() || !((avr->data[UCSR0B] >> RXEN) & 1)) return false;
    const uint8_t format = avr->data[UCSR0C];
    const int size = 5 + ((format >> 1) & 3);
    const uint32_t data = toSend.front() & ((1u << size) - 1);
    toSend.pop_front();
    frame = data << 1; // after the start bit
    bits = 1 + size;
    if (format & 0x20)
    {
        bool parity = format & 0x10;
        for (int bit = 0; bit < size; bit++) parity ^= (data >> bit) & 1;
        frame |= (uint32_t)parity << bits++;
    }
    for (int stops = format & 8 ? 2 : 1; stops > 0; stops--) frame |= 1u << bits++;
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
    serial.bitStart += serial.clock.rate() / (serial.rate > 0 ? serial.rate : serial.baudRate());
    serial.pins.setSerial(level);
    return std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(serial.bitStart));
}

double UnoSerial::baudRate() const
{
    const int divider = avr->data[UBRR0L] | (avr->data[UBRR0L + 1] & 0x0F) << 8;
    const bool doubleSpeed = avr->data[UCSR0A] & 2;
    return clock.rate() / (doubleSpeed ? 8 : 16) / (divider + 1);
}
