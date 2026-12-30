// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>

#include <sim_avr.h>

#include "UartFormat.h"
#include "UnoClock.h"
#include "UnoPins.h"

// The other end of the serial port of the board: the USB chip. What it sends
// goes bit by bit on pin 0, whatever the chip is doing, and what it gets is
// what it reads on pin 1.
class UnoSerial
{
public:
    UnoSerial(const UnoClock &clock, UnoPins &pins) : clock(clock), pins(pins) {}
    UnoSerial(const UnoSerial &) = delete;
    UnoSerial &operator=(const UnoSerial &) = delete;

    void attach(avr_t *chip);
    // What is waiting to go in is lost.
    void restart();

    void onByte(std::function<void(uint8_t byte)> callback) { received = std::move(callback); }
    void send(const std::string &bytes);
    // In bits per second, or 0 for that of the program.
    void setRate(double bauds) { rate = bauds; }
    double baudRate() const;

private:
    static avr_cycle_count_t onSample(avr_t *, avr_cycle_count_t when, void *param);
    void startBit();
    UartFormat format() const; // that of the program
    double bitCycles() const;
    bool listening() const;
    static void onEnable(avr_irq_t *, uint32_t enabled, void *param);
    static avr_cycle_count_t onBit(avr_t *, avr_cycle_count_t when, void *param);
    void begin(avr_cycle_count_t delay);
    bool nextFrame();

    const UnoClock &clock;
    UnoPins &pins;
    avr_t *avr = nullptr;
    std::function<void(uint8_t)> received;
    std::deque<uint8_t> toSend;
    double rate = 0;
    bool sending = false;
    double bitStart = 0; // in cycles
    uint32_t frame = 0;  // the bits that are left of the byte
    int bits = 0;
    bool receiving = false;
    double sampleTime = 0, sampleStep = 0; // in cycles
    int sampled = 0;
    uint32_t value = 0;
};
