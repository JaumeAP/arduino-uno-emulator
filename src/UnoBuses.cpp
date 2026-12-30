// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoBuses.h"

#include <stdexcept>

#include <avr_spi.h>
#include <avr_twi.h>
#include <sim_io.h>

// ATmega328P data space, and the bits of SPCR
static constexpr avr_io_addr_t SPCR = 0x4C;
static constexpr uint8_t MSTR = 1 << 4, SPE = 1 << 6;

void UnoBuses::attach(avr_t *chip)
{
    avr = chip;
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_SPI_GETIRQ(0), SPI_IRQ_OUTPUT), onSpiByte, this);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_TWI_GETIRQ(0), TWI_IRQ_OUTPUT), onI2cMessage, this);
}

void UnoBuses::addI2c(int address, I2cDevice device)
{
    if (address < 0 || address > 127) throw std::out_of_range("an I2C address has 7 bits");
    chosen = nullptr;
    devices[address] = std::move(device);
}

// The byte that the chip has sent as a master; the answer is what it reads in
// that same exchange.
void UnoBuses::onSpiByte(avr_irq_t *, uint32_t value, void *param)
{
    const UnoBuses &buses = *(UnoBuses *)param;
    if (!buses.spi || (buses.avr->data[SPCR] & (SPE | MSTR)) != (SPE | MSTR)) return;
    const uint8_t answer = buses.spi((uint8_t)value);
    avr_raise_irq(avr_io_getirq(buses.avr, AVR_IOCTL_SPI_GETIRQ(0), SPI_IRQ_INPUT), answer);
}

void UnoBuses::onI2cMessage(avr_irq_t *, uint32_t value, void *param)
{
    UnoBuses &buses = *(UnoBuses *)param;
    avr_twi_msg_irq_t message;
    message.u.v = value;
    const auto &twi = message.u.twi;
    const auto answer = [&](uint8_t what, uint8_t data) {
        avr_raise_irq(avr_io_getirq(buses.avr, AVR_IOCTL_TWI_GETIRQ(0), TWI_IRQ_INPUT),
                      avr_twi_irq_msg(what, twi.addr, data));
    };
    if (twi.msg & TWI_COND_STOP)
    {
        if (buses.chosen && buses.chosen->stop) buses.chosen->stop();
        buses.chosen = nullptr;
    }
    if (twi.msg & TWI_COND_START)
    {
        const auto found = buses.devices.find(twi.addr >> 1);
        buses.chosen = found == buses.devices.end() ? nullptr : &found->second;
        if (!buses.chosen) return;
        if (buses.chosen->start) buses.chosen->start(twi.addr & 1);
        answer(TWI_COND_ACK, 1);
    }
    if (!buses.chosen) return;
    if (twi.msg & TWI_COND_WRITE)
    {
        const bool taken = !buses.chosen->write || buses.chosen->write(twi.data);
        answer(TWI_COND_ACK, taken);
    }
    if (twi.msg & TWI_COND_READ) answer(TWI_COND_READ, buses.chosen->read ? buses.chosen->read() : 0xFF);
}
