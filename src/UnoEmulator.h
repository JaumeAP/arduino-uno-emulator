// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <string>

#include <sim_avr.h>

// An Arduino UNO R3 that runs a compiled program, a .hex file, one instruction
// at a time. What is wired to the board is up to the program that uses this:
// it moves the pins, reads and writes the serial port, and sees the restarts.
//
// Times are in seconds since power-on. They go on through a restart, and so do
// the pins that are driven and the events of at().
class UnoEmulator
{
public:
    static constexpr uint32_t CPU_HZ = 16000000;
    static constexpr int A0 = 14; // the pin numbers are Arduino's: 0 to 19

    // Throws std::runtime_error if the file cannot be read, or is not a whole
    // .hex file.
    explicit UnoEmulator(const std::string &hexFile);
    ~UnoEmulator();
    UnoEmulator(const UnoEmulator &) = delete;
    UnoEmulator &operator=(const UnoEmulator &) = delete;

    // False if the program stopped for good before `end`: it crashed, or it
    // went to sleep with the interrupts off.
    bool runUntil(double end);
    double seconds() const { return (double)avr->cycle / CPU_HZ; }

    // Calls `event` at that time with the time. It returns the time of its
    // next call, or a negative number not to be called again.
    using Event = std::function<double(double now)>;
    void at(double time, Event event);

    // -------------------------
    // PINS
    // -------------------------

    // Wires a pin to 5 V or to GND. A pin never set is in the air, where its
    // pull-up counts.
    void setPin(int pin, bool high);
    bool pin(int pin) const;
    bool isOutput(int pin) const;
    bool hasPullUp(int pin) const;
    // Called when the level of a pin changes, whoever changes it.
    void onPin(int pin, std::function<void(bool high)> callback);
    // `input` is 0 for A0, and so on.
    void setAnalog(int input, double volts);

    // -------------------------
    // SERIAL PORT
    // -------------------------

    void onSerial(std::function<void(uint8_t byte)> callback) { serialCallback = std::move(callback); }
    // Goes out as fast as the port of the program takes it. What is waiting is
    // lost in a restart.
    void sendSerial(const std::string &bytes);
    // The rate the program set, which is not exactly the one it asked for.
    double baudRate() const;

    // -------------------------
    // RESTARTS AND FAULTS
    // -------------------------

    // Called at power-on too.
    void onStart(std::function<void()> callback) { startCallback = std::move(callback); }
    int restarts() const { return starts > 0 ? starts - 1 : 0; }
    // Stops the program where it is, as if in an endless loop, until the
    // watchdog restarts the board.
    void hang();

    // Memory and registers, by their address in the data space.
    uint8_t read(uint16_t address) const { return avr->data[address]; }
    void write(uint16_t address, uint8_t value);

    // -------------------------
    // MEASUREMENTS
    // -------------------------

    // The longest run of RAM that nothing has written to since power-on: what
    // is left between the variables and the stack.
    int untouchedRam() const;
    // The longest the program has kept interrupts off, once
    // measureInterruptsOff() has been called and until the next restart.
    double longestInterruptsOffUs() const { return longestOffUs; }
    void measureInterruptsOff() { measuringOff = true; }

    // simavr's own chip, for what is not here, such as its I2C and SPI.
    avr_t *chip() { return avr; }

private:
    struct Scheduled
    {
        UnoEmulator *board;
        Event event;
        avr_cycle_count_t next;
    };
    struct PinWatch
    {
        std::function<void(bool)> callback;
    };

    static avr_cycle_count_t onEvent(avr_t *, avr_cycle_count_t when, void *param);
    static void onSerialByte(avr_irq_t *, uint32_t value, void *param);
    static void onSerialReady(avr_irq_t *, uint32_t value, void *param);
    static void onSerialFull(avr_irq_t *, uint32_t value, void *param);

    void schedule(Scheduled &scheduled);
    void started();
    void flushSerial();
    void watchInterrupts();
    avr_irq_t *pinIrq(int pin) const;

    avr_t *avr = nullptr;
    std::list<Scheduled> events;
    std::list<PinWatch> pinWatches;
    std::array<int8_t, 20> driven;

    std::function<void(uint8_t)> serialCallback;
    std::function<void()> startCallback;
    std::deque<uint8_t> toSend;
    bool serialReady = false, flushing = false;

    int starts = 0;
    bool atStart = false;
    avr_flashaddr_t hungAt = 0;
    bool hung = false;
    uint8_t replaced[2] = {};

    bool measuringOff = false, off = false;
    avr_cycle_count_t offSince = 0;
    double longestOffUs = 0;
};
