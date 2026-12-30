// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <vector>

#include <sim_avr.h>

// The clocks of the parts of the chip, which a sleep mode or the register PRR
// stops: a part without its clock stays as it was, and goes on from there. PRR
// also closes the registers of the part, as the datasheet says. The timers look
// at PRR themselves.
class UnoClocks
{
public:
    enum Part
    {
        TIMERS, // 0 and 1
        TIMER2,
        UART,
        SPI,
        TWI,
        ADC,
        COMPARATOR,
        EEPROM,
        PARTS
    };

    UnoClocks() = default;
    UnoClocks(const UnoClocks &) = delete;
    UnoClocks &operator=(const UnoClocks &) = delete;

    void attach(avr_t *chip);
    // simavr has reset the chip.
    void restart();

    // For a sleep mode, and back when it ends.
    void stopAsleep(Part part) { stop(part, ASLEEP); }
    void wakeUp();
    bool runs(Part part) const { return !stopped[part]; }

private:
    enum Reason : uint8_t
    {
        ASLEEP = 1,
        POWER = 2
    };
    // Something that a part was to do later.
    struct Pending
    {
        avr_cycle_timer_t action;
        void *param;
        avr_cycle_count_t cycle;
    };
    struct Closed
    {
        avr_io_read_t read;
        void *readParam;
        avr_io_write_t write;
        void *writeParam;
    };

    void stop(Part part, Reason reason);
    void start(Part part, Reason reason);
    static void onPowerReduction(avr_irq_t *, uint32_t value, void *param);
    void close(avr_io_addr_t address);
    void open(avr_io_addr_t address);

    avr_t *avr = nullptr;
    std::array<uint8_t, PARTS> stopped = {}; // for these reasons
    std::array<avr_cycle_count_t, PARTS> since = {};
    std::array<std::vector<Pending>, PARTS> pending;
    std::map<avr_io_addr_t, Closed> closed;
};
