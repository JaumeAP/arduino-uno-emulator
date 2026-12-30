// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>

#include <sim_avr.h>

// The serial port of the board, both ways.
class UnoSerial
{
public:
    UnoSerial() = default;
    UnoSerial(const UnoSerial &) = delete;
    UnoSerial &operator=(const UnoSerial &) = delete;

    void attach(avr_t *chip);
    // What is waiting to go in is lost.
    void restart() { toSend.clear(); }

    void onByte(std::function<void(uint8_t byte)> callback) { received = std::move(callback); }
    void send(const std::string &bytes);
    // `cpuHz` is the clock of the chip.
    double baudRate(double cpuHz) const;
    // Asleep, the chip loses what is sent to it.
    void setAsleep(bool nowAsleep);

private:
    static void onOutput(avr_irq_t *, uint32_t value, void *param);
    static void onReady(avr_irq_t *, uint32_t value, void *param);
    static void onFull(avr_irq_t *, uint32_t value, void *param);
    void flush();

    avr_t *avr = nullptr;
    std::function<void(uint8_t)> received;
    std::deque<uint8_t> toSend;
    bool ready = false, flushing = false, asleep = false;
};
