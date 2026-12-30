// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <map>

#include <sim_avr.h>

// What is wired to the SPI and to the I2C bus, for who has no use for their
// waveforms: each device gets and gives whole bytes, and takes no time.
class UnoBuses
{
public:
    // A device on the I2C bus, as a slave. What is left empty is not called,
    // every byte is then acknowledged, and reads as 0xFF.
    struct I2cDevice
    {
        std::function<void(bool reading)> start;  // it has been addressed
        std::function<bool(uint8_t byte)> write;  // false not to acknowledge it
        std::function<uint8_t()> read;
        std::function<void()> stop;
    };

    UnoBuses() = default;
    UnoBuses(const UnoBuses &) = delete;
    UnoBuses &operator=(const UnoBuses &) = delete;

    void attach(avr_t *chip);
    // simavr has reset the chip.
    void restart() { chosen = nullptr; }

    void addI2c(int address, I2cDevice device);
    void onSpi(std::function<uint8_t(uint8_t)> exchange) { spi = std::move(exchange); }

private:
    static void onSpiByte(avr_irq_t *, uint32_t value, void *param);
    static void onI2cMessage(avr_irq_t *, uint32_t value, void *param);

    avr_t *avr = nullptr;
    std::function<uint8_t(uint8_t)> spi;
    std::map<int, I2cDevice> devices; // by their address, of 7 bits
    I2cDevice *chosen = nullptr;      // the one that was addressed
};
