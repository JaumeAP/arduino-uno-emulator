// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The SPI of the ATmega328P, bit by bit on its four pins, as its datasheet
// tells: it takes the place of simavr's avr_spi.c, which moves whole bytes.
// simavr makes it itself, by calling avr_spi_init().
#include <cstring>

#include <avr_spi.h>

#include "Atmega328p.h"
#include "UnoParts.h"

using namespace m328p;

// The bits of SPCR and SPSR
static constexpr uint8_t CPHA = 1 << 2, CPOL = 1 << 3, DORD = 1 << 5;
static constexpr uint8_t SPI2X = 1 << 0, WCOL = 1 << 6, SPIF = 1 << 7;
static constexpr int SS = 2, MOSI = 3, MISO = 4, SCK = 5; // of port B

namespace
{

struct Spi
{
    avr_io_t io; // first, so that simavr's pointer to it is one to the port
    avr_spi_t *regs;
    avr_ioport_t *port;
    bool stopped;

    bool moving;         // a byte is on its way
    int half;            // of the 16 halves of its clock, as a master
    int bits;            // how many have come in
    uint8_t in, out;     // the shift register, as it comes and as it goes
    uint8_t received;    // what SPDR reads
    bool seen;           // SPSR was read with a flag up: SPDR clears it
    bool mosi, miso;     // the levels that it puts out

    avr_t *avr() const { return io.avr; }
    uint8_t control() const { return avr()->data[regs->r_spcr]; }
    uint8_t status() const { return avr()->data[regs->r_spsr]; }
    void setStatus(uint8_t value) const { avr_core_watch_write(avr(), regs->r_spsr, value); }
    bool on() const { return control() & SPE; }
    bool master() const { return (control() & (SPE | MSTR)) == (SPE | MSTR); }
    bool selected() const { return on() && !master() && !avr_ioport_level(port, SS); }
    bool phase() const { return control() & CPHA; }
    bool idleClock() const { return control() & CPOL; }
    avr_cycle_count_t halfClock() const
    {
        static constexpr uint8_t HALF[4] = {2, 8, 32, 64};
        return HALF[control() & 3] >> (status() & SPI2X);
    }

    bool nextOut() const { return (out >> (control() & DORD ? bits : 7 - bits)) & 1; }
    void takeBit(bool level) { in |= level << (control() & DORD ? bits : 7 - bits), bits++; }
    void putOut();
    void connectPins();
    void byteDone();
    avr_cycle_count_t halfDone(avr_cycle_count_t when);
    void clockEdge(bool level);
    void checkSelect();
};

// -------------------------
// THE PINS
// -------------------------

void Spi::putOut()
{
    if (bits > 7) return;
    if (master()) mosi = nextOut();
    else miso = nextOut();
    connectPins();
}

void Spi::connectPins()
{
    const bool slave = on() && !master();
    avr_ioport_override(port, 1, MOSI, master(), mosi);
    if (!master()) avr_ioport_override(port, 1, SCK, false, false);
    else if (!moving) avr_ioport_override(port, 1, SCK, true, idleClock());
    avr_ioport_override(port, 1, MISO, slave, miso);
    avr_ioport_force(port, MISO, master() || (slave && !selected()) ? -1 : 0);
    for (int bit : {SS, MOSI, SCK}) avr_ioport_force(port, bit, slave ? -1 : 0);
}

// -------------------------
// A BYTE
// -------------------------

avr_cycle_count_t onHalf(avr_t *, avr_cycle_count_t when, void *param) { return ((Spi *)param)->halfDone(when); }

// Each half of the clock ends in an edge: one of them takes the bit that comes,
// and the other one puts out the next.
avr_cycle_count_t Spi::halfDone(avr_cycle_count_t when)
{
    const bool leading = half % 2 == 0, takes = leading != phase();
    if (takes) takeBit(avr_ioport_level(port, MISO));
    half++;
    const avr_cycle_count_t next = when + halfClock();
    avr_ioport_override(port, 1, SCK, true, idleClock() == !leading);
    if (!takes) putOut();
    if (half < 16) return next;
    byteDone();
    return 0;
}

void Spi::byteDone()
{
    const uint8_t sent = out;
    received = out = in;
    in = 0;
    bits = 0;
    moving = false;
    // Who is at the other side as a whole byte can give its own now.
    avr_raise_irq(io.irq + SPI_IRQ_OUTPUT, sent);
    avr_raise_interrupt(avr(), &regs->spi);
}

void onByteIn(avr_irq_t *, uint32_t value, void *param)
{
    Spi &spi = *(Spi *)param;
    if (!spi.on() || spi.stopped) return;
    if (spi.master())
    {
        spi.received = value;
        return;
    }
    spi.in = value;
    spi.byteDone();
}

// As a slave, with the clock of another one.
void Spi::clockEdge(bool level)
{
    if (stopped || !selected()) return;
    const bool leading = level != idleClock();
    if (leading == phase())
    {
        putOut();
        return;
    }
    moving = true;
    takeBit(avr_ioport_level(port, MOSI));
    if (bits == 8) byteDone();
}

void Spi::checkSelect()
{
    if (!on() || stopped) return;
    if (!master())
    {
        moving = false;
        bits = in = 0;
        if (selected() && !phase()) putOut();
        connectPins();
        return;
    }
    // Another master takes the bus: this one lets it go.
    if ((avr_ioport_ddr(port) >> SS) & 1 || avr_ioport_level(port, SS)) return;
    avr_cycle_timer_cancel(avr(), onHalf, this);
    moving = false;
    avr_core_watch_write(avr(), regs->r_spcr, control() & ~MSTR);
    connectPins();
    avr_raise_interrupt(avr(), &regs->spi);
}

void onClockPin(avr_irq_t *irq, uint32_t value, void *param)
{
    if (!irq->value != !value) ((Spi *)param)->clockEdge(value);
}

void onSelectPin(avr_irq_t *irq, uint32_t value, void *param)
{
    if (!irq->value != !value) ((Spi *)param)->checkSelect();
}

// -------------------------
// REGISTERS
// -------------------------

void clearSeen(Spi &spi)
{
    if (!spi.seen) return;
    spi.seen = false;
    cancelInterrupt(spi.avr(), &spi.regs->spi);
    spi.setStatus(spi.status() & ~WCOL);
}

uint8_t onDataRead(avr_t *avr, avr_io_addr_t address, void *param)
{
    Spi &spi = *(Spi *)param;
    if (!spi.stopped) clearSeen(spi);
    avr->data[address] = spi.received;
    return avr_core_watch_read(avr, address);
}

void onDataWrite(avr_t *avr, avr_io_addr_t, uint8_t value, void *param)
{
    Spi &spi = *(Spi *)param;
    clearSeen(spi);
    if (spi.moving)
    {
        spi.setStatus(spi.status() | WCOL);
        return;
    }
    spi.out = value;
    if (!spi.master())
    {
        if (spi.selected() && !spi.phase()) spi.putOut();
        return;
    }
    spi.moving = true;
    spi.half = spi.bits = spi.in = 0;
    if (!spi.phase()) spi.putOut();
    avr_cycle_timer_register(avr, spi.halfClock(), onHalf, &spi);
}

uint8_t onStatusRead(avr_t *avr, avr_io_addr_t address, void *param)
{
    Spi &spi = *(Spi *)param;
    if (!spi.stopped && (spi.status() & (SPIF | WCOL))) spi.seen = true;
    return avr_core_watch_read(avr, address);
}

void onStatusWrite(avr_t *, avr_io_addr_t, uint8_t value, void *param)
{
    Spi &spi = *(Spi *)param;
    spi.setStatus((spi.status() & ~SPI2X) | (value & SPI2X));
}

void onControlWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Spi &spi = *(Spi *)param;
    const uint8_t before = spi.control();
    avr_core_watch_write(avr, address, value);
    if ((before ^ value) & (SPE | MSTR))
    {
        avr_cycle_timer_cancel(avr, onHalf, &spi);
        spi.moving = false;
        spi.bits = spi.in = 0;
    }
    spi.connectPins();
    // Whoever holds SS low already has the bus; one in the air does not.
    const bool wired = (spi.port->external.pull_mask >> SS) & 1;
    if (spi.master() && wired) spi.checkSelect();
    if (spi.status() & SPIF) avr_raise_interrupt(avr, &spi.regs->spi);
}

// -------------------------
// THE PART OF THE CHIP
// -------------------------

void onReset(avr_io_t *io)
{
    Spi &spi = *(Spi *)io;
    avr_cycle_timer_cancel(io->avr, onHalf, &spi);
    spi.port = portOf(io->avr, 'B');
    spi.stopped = spi.moving = spi.seen = spi.mosi = spi.miso = false;
    spi.half = spi.bits = 0;
    spi.in = spi.out = spi.received = 0;
    avr_irq_register_notify(spi.port->io.irq + SCK, onClockPin, &spi);
    avr_irq_register_notify(spi.port->io.irq + SS, onSelectPin, &spi);
    avr_irq_register_notify(io->irq + SPI_IRQ_INPUT, onByteIn, &spi);
}

int onRequest(avr_io_t *io, uint32_t request, void *param)
{
    if (request == STOP_CLOCK && !strcmp(((StopClock *)param)->kind, io->kind))
        ((Spi *)io)->stopped = ((StopClock *)param)->stopped;
    if (request == RELEASE) ((Released *)param)->emplace_back((Spi *)io);
    return -1;
}

const char *const IRQ_NAMES[SPI_IRQ_COUNT] = {"8<in", "8<out"};

} // namespace

extern "C" void avr_spi_init(avr_t *avr, avr_spi_t *regs)
{
    Spi *spi = new Spi();
    spi->io.kind = SPI_KIND;
    spi->io.irq_names = const_cast<const char **>(IRQ_NAMES);
    spi->io.reset = onReset;
    spi->io.ioctl = onRequest;
    spi->regs = regs;
    avr_register_io(avr, &spi->io);
    avr_register_vector(avr, &regs->spi);
    avr_io_setirqs(&spi->io, AVR_IOCTL_SPI_GETIRQ(regs->name), SPI_IRQ_COUNT, nullptr);

    avr_register_io_write(avr, regs->r_spdr, onDataWrite, spi);
    avr_register_io_read(avr, regs->r_spdr, onDataRead, spi);
    avr_register_io_write(avr, regs->r_spcr, onControlWrite, spi);
    avr_register_io_write(avr, regs->r_spsr, onStatusWrite, spi);
    avr_register_io_read(avr, regs->r_spsr, onStatusRead, spi);
}
