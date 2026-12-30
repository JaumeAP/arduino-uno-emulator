// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <sim_avr.h>

#include "UnoAdcTriggers.h"
#include "UnoBuses.h"
#include "UnoClock.h"
#include "UnoClocks.h"
#include "UnoEvents.h"
#include "UnoInterrupts.h"
#include "UnoMeasurements.h"
#include "UnoPins.h"
#include "UnoSerial.h"
#include "UnoSleep.h"

// An Arduino UNO R3 that runs a compiled program, a .hex file, one instruction
// at a time. What is wired to the board is up to the program that uses this:
// it moves the pins, reads and writes the serial port, and sees the restarts.
//
// Times are in seconds since the chip first started, 65 ms after power-on.
// They go on through a restart, and so do the pins that are driven and the
// events of at().
class UnoEmulator
{
public:
    static constexpr uint32_t CPU_HZ = UNO_CPU_HZ;
    static constexpr int A0 = 14; // the pin numbers are Arduino's: 0 to 19

    // Throws std::runtime_error if the file cannot be read, or is not a whole
    // .hex file that fits in the flash.
    explicit UnoEmulator(const std::string &hexFile);
    ~UnoEmulator();
    UnoEmulator(const UnoEmulator &) = delete;
    UnoEmulator &operator=(const UnoEmulator &) = delete;

    // False if the program stopped for good before `end`: it crashed, or it
    // went to sleep with the interrupts off.
    bool runUntil(double end);
    double seconds() const { return clock.seconds(avr->cycle); }

    // Calls `event` at that time with the time. It returns the time of its
    // next call, or a negative number not to be called again.
    using Event = UnoEvents::Event;
    void at(double time, Event event) { events.at(time, std::move(event)); }

    // -------------------------
    // PINS
    // -------------------------

    // Wires a pin to 5 V or to GND. A pin never set is in the air, where its
    // pull-up counts.
    void setPin(int pin, bool high) { pins.set(pin, high); }
    // Wires a pin to a voltage: that of a digital input counts as high from
    // 3 V, as low up to 1.5 V, and leaves it as it was in between. The analog
    // comparator sees it too, on pins 6 and 7.
    void setVoltage(int pin, double volts) { pins.setVoltage(pin, volts); }
    // The same for an analog input: `input` is 0 for A0, and so on.
    void setAnalog(int input, double volts);
    bool pin(int pin) const { return pins.level(pin); }
    bool isOutput(int pin) const { return pins.isOutput(pin); }
    bool hasPullUp(int pin) const { return pins.hasPullUp(pin); }
    // Called when the level of a pin changes, whoever changes it.
    void onPin(int pin, std::function<void(bool high)> callback) { pins.watch(pin, std::move(callback)); }

    // -------------------------
    // SERIAL PORT
    // -------------------------

    void onSerial(std::function<void(uint8_t byte)> callback) { serial.onByte(std::move(callback)); }
    // Goes bit by bit on pin 0, one byte after another, from when the program has
    // the port on, or at once after setSerialRate(). As with a real board, a program that does not read in time
    // loses bytes, and so does a chip in a deep sleep. What is waiting is lost in
    // a restart.
    void sendSerial(const std::string &bytes) { serial.send(bytes); }
    // Makes the other end a computer set to that rate, in bits per second: it
    // sends and reads at it, whatever the program set, and without waiting for the
    // program. 0 goes back to the rate of the program.
    void setSerialRate(double bauds) { serial.setRate(bauds); }
    // The rate the program set, which is not exactly the one it asked for.
    double baudRate() const { return serial.baudRate(); }

    // -------------------------
    // SPI AND I2C
    // -------------------------

    // Devices that take and give whole bytes, at once. One that follows the
    // waveforms is wired to the pins instead, with onPin() and setPin().

    // Called with each byte that the program sends as SPI master; what it
    // returns is what the program reads. Which chip is selected, pin() tells.
    void onSpi(std::function<uint8_t(uint8_t byte)> exchange) { buses.onSpi(std::move(exchange)); }
    // A device on the I2C bus, at its address of 7 bits.
    using I2cDevice = UnoBuses::I2cDevice;
    void addI2cDevice(int address, I2cDevice device) { buses.addI2c(address, std::move(device)); }

    // -------------------------
    // THE BOARD
    // -------------------------

    // Presses the reset button and lets it go. A computer that opens the serial
    // port does the same. It happens when the board runs again.
    void reset();

    // The supply, 5 V unless told otherwise. Below 2.7 V the chip stops, and
    // starts again when it comes back; from close to 0 V that is a power-on,
    // which loses the RAM but not the EEPROM.
    void setSupply(double volts);

    // The 1024 bytes that the program keeps without power. A shorter one
    // leaves the rest as it is.
    std::vector<uint8_t> eeprom() const;
    void setEeprom(const std::vector<uint8_t> &bytes);

    // What the sensor inside the chip feels: 25 C unless told otherwise.
    void setTemperature(double celsius);

    // How far the clock is from 16 MHz, in parts per million: up to 5000 or so
    // either way in a real board, whose clock is a ceramic resonator.
    void setClockError(double ppm);

    // Puts a bootloader in the last 512 bytes, before the board runs, and
    // starts there as a real UNO does. The one of the UNO is
    // optiboot_atmega328.hex, which comes with the Arduino core. Throws
    // std::runtime_error if the file is not one.
    void loadBootloader(const std::string &hexFile);

    // -------------------------
    // RESTARTS AND FAULTS
    // -------------------------

    // Called at power-on too.
    void onStart(std::function<void()> callback) { startCallback = std::move(callback); }
    int restarts() const { return starts > 0 ? starts - 1 : 0; }
    // Stops the program where it is, as if in an endless loop, until the
    // watchdog restarts the board.
    void hang();

    // Memory and registers, by their address in the data space, which ends at
    // 0x8FF: past it, std::out_of_range.
    uint8_t read(uint16_t address) const;
    void write(uint16_t address, uint8_t value);

    // -------------------------
    // MEASUREMENTS
    // -------------------------

    // The longest run of RAM that nothing has written to since power-on: what
    // is left between the variables and the stack.
    int untouchedRam() const { return measurements.untouchedRam(); }
    // The longest the program has kept interrupts off, once
    // measureInterruptsOff() has been called and until the next restart.
    double longestInterruptsOffUs() const { return measurements.longestInterruptsOffUs(); }
    void measureInterruptsOff() { measurements.measureInterruptsOff(); }

    // simavr's own chip, for what is not here.
    avr_t *chip() { return avr; }

private:
    // The bits of MCUSR
    static constexpr uint8_t POWER_ON = 1, EXTERNAL_RESET = 2, BROWN_OUT = 4, WATCHDOG_RESET = 8;

    void started();
    void resetNow();
    void afterReset(avr_cycle_count_t cycle, uint8_t causes);
    bool runInstruction();

    avr_t *avr = nullptr;
    UnoClock clock;
    UnoEvents events{clock};
    UnoPins pins;
    UnoSerial serial{clock, pins};
    UnoClocks clocks;
    UnoAdcTriggers triggers{clocks};
    UnoInterrupts interrupts;
    UnoSleep sleep{clocks};
    UnoMeasurements measurements;
    UnoBuses buses;
    std::function<void()> startCallback;

    int starts = 0;
    bool atStart = false;
    uint8_t resetCauses = 0;
    bool resetDue = false, noSupply = false, ramLost = false;
    avr_cycle_count_t startsAt = 0; // the end of the last reset
    avr_flashaddr_t hungAt = 0;
    bool hung = false;
    uint8_t replaced[2] = {};
};
