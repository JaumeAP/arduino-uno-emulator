// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoSerial.h"

#include <avr_uart.h>

static constexpr avr_io_addr_t UCSR0A_ADDRESS = 0xC0, UBRR0L_ADDRESS = 0xC4;

void UnoSerial::attach(avr_t *chip)
{
    avr = chip;
    uint32_t uartFlags = 0;
    avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &uartFlags);
    uartFlags &= ~(AVR_UART_FLAG_STDIO | AVR_UART_FLAG_POLL_SLEEP);
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &uartFlags);

    avr_irq_t *uart = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), 0);
    avr_irq_register_notify(uart + UART_IRQ_OUTPUT, onOutput, this);
    avr_irq_register_notify(uart + UART_IRQ_OUT_XON, onReady, this);
    avr_irq_register_notify(uart + UART_IRQ_OUT_XOFF, onFull, this);
}

void UnoSerial::onOutput(avr_irq_t *, uint32_t value, void *param)
{
    UnoSerial &serial = *(UnoSerial *)param;
    if (serial.received) serial.received((uint8_t)value);
}

void UnoSerial::onReady(avr_irq_t *, uint32_t value, void *param)
{
    if (!value) return;
    ((UnoSerial *)param)->ready = true;
    ((UnoSerial *)param)->flush();
}

void UnoSerial::onFull(avr_irq_t *, uint32_t value, void *param)
{
    if (value) ((UnoSerial *)param)->ready = false;
}

void UnoSerial::setAsleep(bool nowAsleep)
{
    asleep = nowAsleep;
    if (asleep) toSend.clear();
}

void UnoSerial::send(const std::string &bytes)
{
    if (asleep) return;
    toSend.insert(toSend.end(), bytes.begin(), bytes.end());
    flush();
}

void UnoSerial::flush()
{
    if (flushing) return;
    flushing = true;
    avr_irq_t *input = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
    while (ready && !toSend.empty())
    {
        const uint8_t byte = toSend.front();
        toSend.pop_front();
        avr_raise_irq(input, byte);
    }
    flushing = false;
}

double UnoSerial::baudRate(double cpuHz) const
{
    const int divider = avr->data[UBRR0L_ADDRESS] | (avr->data[UBRR0L_ADDRESS + 1] & 0x0F) << 8;
    const bool doubleSpeed = avr->data[UCSR0A_ADDRESS] & 2;
    return cpuHz / (doubleSpeed ? 8 : 16) / (divider + 1);
}
