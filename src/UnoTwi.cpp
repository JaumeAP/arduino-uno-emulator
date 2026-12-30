// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The two-wire interface (I2C) of the ATmega328P, bit by bit on pins A4 (SDA)
// and A5 (SCL), as its datasheet tells: it takes the place of simavr's
// avr_twi.c, which moves whole bytes. simavr makes it itself, by calling
// avr_twi_init().
//
// Both lines are open drain: the chip pulls them low or lets them go. What is
// on the other side can be wired to the pins, or be a device by simavr's
// messages (TWI_IRQ_OUTPUT and TWI_IRQ_INPUT), for which the lines are moved
// here as it would move them.
#include <cstring>

#include <avr_twi.h>

#include "Atmega328p.h"
#include "UnoParts.h"

using namespace m328p;

// The bits of TWCR and of TWAR
static constexpr uint8_t TWIE = 1 << 0, TWEN = 1 << 2, TWWC = 1 << 3, TWSTO = 1 << 4, TWSTA = 1 << 5,
                         TWEA = 1 << 6, TWINT = 1 << 7;
static constexpr uint8_t TWGCE = 1 << 0;
static constexpr int SDA = 4, SCL = 5; // of port C

namespace
{

// The values of TWSR, by the names the datasheet tells them by.
enum Status : uint8_t
{
    BUS_ERROR = 0x00,
    START_SENT = 0x08,
    RESTART_SENT = 0x10,
    SEND_ADDRESS_ACK = 0x18,
    SEND_ADDRESS_NACK = 0x20,
    SEND_DATA_ACK = 0x28,
    SEND_DATA_NACK = 0x30,
    ARBITRATION_LOST = 0x38,
    READ_ADDRESS_ACK = 0x40,
    READ_ADDRESS_NACK = 0x48,
    READ_DATA_ACK = 0x50,
    READ_DATA_NACK = 0x58,
    ADDRESSED_TO_RECEIVE = 0x60,
    ADDRESSED_TO_RECEIVE_LOST = 0x68,
    GENERAL_CALL = 0x70,
    GENERAL_CALL_LOST = 0x78,
    RECEIVED_ACK = 0x80,
    RECEIVED_NACK = 0x88,
    GENERAL_RECEIVED_ACK = 0x90,
    GENERAL_RECEIVED_NACK = 0x98,
    STOPPED_AS_SLAVE = 0xA0,
    ADDRESSED_TO_SEND = 0xA8,
    ADDRESSED_TO_SEND_LOST = 0xB0,
    SENT_ACK = 0xB8,
    SENT_NACK = 0xC0,
    SENT_LAST_ACK = 0xC8,
    NO_STATE = 0xF8
};

enum Driver
{
    CHIP,
    DEVICE // the one that speaks by messages
};
enum class Role
{
    None,
    MasterSends,
    MasterReceives,
    SlaveReceives,
    SlaveSends
};
// What the master does when SCL is high again.
enum class Next
{
    Bit,
    Stop,
    Restart
};

struct Twi
{
    avr_io_t io; // first, so that simavr's pointer to it is one to the part
    avr_twi_t *regs;
    avr_ioport_t *port;
    LastingInterrupt interrupt;
    ClockStop power;

    bool sdaPull[2], sclPull; // who holds a line low
    bool sda, scl;            // the lines, as last seen
    bool looking;             // a look at the lines is due
    bool busy;                // between a START and a STOP

    // The byte that is on the lines.
    int bits; // that have come, 9 with the acknowledge
    uint8_t shift, out;
    bool acknowledged, isAddress;

    Role role;
    bool master;   // the clock is its own
    bool general;  // addressed by the general call
    bool lost;     // the arbitration
    bool lastByte; // sent as a slave with TWEA off
    bool wantsStart, startAfterStop;
    Next next;

    // The device by messages
    bool deviceTalks, deviceAcks, deviceSends;
    uint8_t deviceData, address;

    avr_t *avr() const { return io.avr; }
    uint8_t reg(avr_io_addr_t address) const { return avr()->data[address]; }
    void setReg(avr_io_addr_t address, uint8_t value) const { avr_core_watch_write(avr(), address, value); }
    uint8_t control() const { return reg(regs->r_twcr); }
    void setControl(uint8_t value) const { setReg(regs->r_twcr, value); }
    bool on() const { return (control() & TWEN) && !(reg(PRR) & PRTWI); }
    bool flag() const { return control() & TWINT; }
    bool slave() const { return role == Role::SlaveReceives || role == Role::SlaveSends; }
    // Half of a period of SCL, less the cycle that it takes to see an edge.
    avr_cycle_count_t half() const { return 7 + ((uint32_t)reg(regs->r_twbr) << (2 * (reg(regs->r_twsr) & 3))); }

    void connect();
    void pullSda(Driver who, bool low);
    void pullScl(bool low);
    void release();
    void reset();

    void look();
    void started();
    void stopped();
    void rise();
    void fall();
    void eighthBit();
    void byteDone();
    void report(uint8_t status);
    void resume();
    void putBit();
    void requestStart();

    void tell(uint8_t message, uint8_t data) const
    {
        avr_raise_irq(io.irq + TWI_IRQ_OUTPUT, avr_twi_irq_msg(message, address, data));
    }
};

// -------------------------
// THE LINES
// -------------------------

// An open drain pin is an output at 0, or an input.
static void drivePin(avr_ioport_t *port, int bit, bool low)
{
    if (low)
    {
        avr_ioport_override(port, 1, bit, true, false);
        avr_ioport_force(port, bit, 1);
    }
    else
    {
        avr_ioport_force(port, bit, -1);
        avr_ioport_override(port, 1, bit, false, false);
    }
}

void Twi::connect()
{
    if (on())
    {
        drivePin(port, SDA, sdaPull[CHIP] || sdaPull[DEVICE]);
        drivePin(port, SCL, sclPull);
        return;
    }
    for (int bit : {SDA, SCL})
    {
        avr_ioport_override(port, 1, bit, false, false);
        avr_ioport_force(port, bit, 0);
    }
}

void Twi::pullSda(Driver who, bool low)
{
    sdaPull[who] = low;
    connect();
}

void Twi::pullScl(bool low)
{
    sclPull = low;
    connect();
}

// -------------------------
// THE CLOCK OF THE MASTER
// -------------------------

// These are stopped with the clock of the part, in a sleep mode.
avr_cycle_count_t onLowEnd(avr_t *, avr_cycle_count_t, void *param)
{
    ((Twi *)param)->pullScl(false); // and waits for it to rise
    return 0;
}

avr_cycle_count_t onSecondHalf(avr_t *, avr_cycle_count_t, void *param)
{
    Twi &twi = *(Twi *)param;
    twi.pullScl(true);
    twi.report(twi.next == Next::Restart ? RESTART_SENT : START_SENT);
    return 0;
}

avr_cycle_count_t onHighEnd(avr_t *avr, avr_cycle_count_t, void *param)
{
    Twi &twi = *(Twi *)param;
    switch (twi.next)
    {
    case Next::Bit: twi.pullScl(true); break;
    case Next::Stop:
        twi.pullSda(CHIP, false);
        twi.setControl(twi.control() & ~TWSTO);
        twi.master = false;
        twi.role = Role::None;
        twi.next = Next::Bit;
        if (twi.startAfterStop) twi.requestStart();
        twi.startAfterStop = false;
        break;
    case Next::Restart:
        twi.pullSda(CHIP, true);
        avr_cycle_timer_register(avr, twi.half(), onSecondHalf, &twi);
        break;
    }
    return 0;
}

// A START waits for the bus to be free.
avr_cycle_count_t onStart(avr_t *avr, avr_cycle_count_t when, void *param)
{
    Twi &twi = *(Twi *)param;
    if (!twi.wantsStart || !twi.on()) return 0;
    if (twi.busy || !avr_ioport_level(twi.port, SDA) || !avr_ioport_level(twi.port, SCL)) return when + twi.half();
    twi.wantsStart = false;
    twi.master = true;
    twi.next = Next::Bit;
    twi.pullSda(CHIP, true);
    avr_cycle_timer_register(avr, twi.half(), onSecondHalf, &twi);
    return 0;
}

void Twi::requestStart()
{
    wantsStart = true;
    avr_cycle_timer_register(avr(), half(), onStart, this);
}

// -------------------------
// WHAT IS SEEN ON THE LINES
// -------------------------

// Not stopped by a sleep mode: an address wakes the chip.
avr_cycle_count_t onLook(avr_t *, avr_cycle_count_t, void *param)
{
    Twi &twi = *(Twi *)param;
    twi.looking = false;
    twi.look();
    return 0;
}

// The lines are read a cycle after they move, when all pins have their level.
void onLine(avr_irq_t *, uint32_t, void *param)
{
    Twi &twi = *(Twi *)param;
    if (twi.looking || !twi.on()) return;
    twi.looking = true;
    avr_cycle_timer_register(twi.avr(), 1, onLook, &twi);
}

void Twi::look()
{
    const bool newSda = avr_ioport_level(port, SDA), newScl = avr_ioport_level(port, SCL);
    const bool wasSda = sda, wasScl = scl;
    sda = newSda;
    scl = newScl;
    if (!on()) return;
    if (scl && wasScl && sda != wasSda)
    {
        if (sda) stopped();
        else started();
    }
    else if (scl && !wasScl)
        rise();
    else if (!scl && wasScl)
        fall();
}

void Twi::started()
{
    // In the middle of a byte, it is a bus error.
    if (busy && bits > 1 && (slave() || master))
    {
        report(BUS_ERROR);
        return;
    }
    if (role == Role::SlaveReceives) report(STOPPED_AS_SLAVE);
    if (!master) role = Role::None;
    busy = true;
    bits = 0;
    shift = 0;
    isAddress = true;
    lost = general = lastByte = false;
}

void Twi::stopped()
{
    if (busy && bits > 1 && (slave() || master))
    {
        report(BUS_ERROR);
        return;
    }
    busy = false;
    if (role == Role::SlaveReceives) report(STOPPED_AS_SLAVE);
    if (deviceTalks) tell(TWI_COND_STOP, 1);
    deviceTalks = deviceAcks = deviceSends = false;
    pullSda(DEVICE, false);
    if (!master) role = Role::None;
    bits = 0;
}

void Twi::rise()
{
    if (bits < 8)
    {
        shift = shift << 1 | sda;
        // Somebody else holds low a 1 that is its own.
        const bool sends = role == Role::MasterSends || (master && isAddress);
        if (sends && !lost && !sda && (out & (0x80 >> bits)))
        {
            lost = true; // it goes on with the clock to the end of the byte
            pullSda(CHIP, false);
        }
        bits++;
    }
    else
    {
        acknowledged = !sda;
        // A master receiver that does not acknowledge, against one that does.
        if (role == Role::MasterReceives && !isAddress && (control() & TWEA) == 0 && !sda)
        {
            lost = true;
        }
        bits = 9;
    }
    if (master) avr_cycle_timer_register(avr(), half(), onHighEnd, this);
}

void Twi::fall()
{
    // Another master has a shorter clock: this one follows it.
    avr_cycle_timer_cancel(avr(), onHighEnd, this);
    // The STOP or the START that ended it as a slave is still to be seen to.
    if (!master && flag() && (reg(regs->r_twsr) & 0xF8) == STOPPED_AS_SLAVE) pullScl(true);
    if (bits == 9)
    {
        byteDone();
        return;
    }
    if (bits == 8)
        eighthBit();
    else
        putBit();
    // After a START, SCL stays low until TWINT is cleared.
    if (master && !flag()) avr_cycle_timer_register(avr(), half(), onLowEnd, this);
}

// The next bit of who is sending.
void Twi::putBit()
{
    const bool sends = role == Role::SlaveSends || (!lost && (role == Role::MasterSends || (master && isAddress)));
    pullSda(CHIP, sends && bits < 8 && !(out & (0x80 >> bits)));
    if (deviceSends) pullSda(DEVICE, bits < 8 && !(deviceData & (0x80 >> bits)));
}

// The acknowledge comes next: who receives holds SDA low for it.
void Twi::eighthBit()
{
    pullSda(CHIP, false);
    pullSda(DEVICE, false);
    if (isAddress)
    {
        const uint8_t own = reg(regs->r_twar), mask = reg(regs->r_twamr) >> 1;
        const bool call = shift == 0 && (own & TWGCE);
        const bool mine = call || (((shift >> 1) ^ (own >> 1)) & ~mask & 0x7F) == 0;
        if ((!master || lost) && mine && (control() & TWEA))
        {
            general = call;
            role = shift & 1 ? Role::SlaveSends : Role::SlaveReceives;
            pullSda(CHIP, true);
        }
        else if (master && !lost)
        {
            address = shift;
            deviceTalks = true;
            deviceAcks = false;
            tell(TWI_COND_START, 0);
            pullSda(DEVICE, deviceAcks);
        }
        return;
    }
    if (role == Role::SlaveReceives || (role == Role::MasterReceives && !lost))
        pullSda(CHIP, control() & TWEA);
    if (role == Role::MasterSends && !lost && deviceTalks)
    {
        deviceAcks = false;
        tell(TWI_COND_WRITE, shift);
        pullSda(DEVICE, deviceAcks);
    }
}

void Twi::byteDone()
{
    pullSda(CHIP, false);
    pullSda(DEVICE, false);
    const bool ack = acknowledged, address9 = isAddress;
    const uint8_t data = shift;
    bits = 0;
    shift = 0;
    isAddress = false;
    deviceSends = false;
    if (lost) master = false;

    if (address9 && slave())
    {
        setReg(regs->r_twdr, data);
        if (role == Role::SlaveSends) report(lost ? ADDRESSED_TO_SEND_LOST : ADDRESSED_TO_SEND);
        else if (general) report(lost ? GENERAL_CALL_LOST : GENERAL_CALL);
        else report(lost ? ADDRESSED_TO_RECEIVE_LOST : ADDRESSED_TO_RECEIVE);
        lost = false;
        return;
    }
    if (lost && !slave())
    {
        lost = false;
        role = Role::None;
        report(ARBITRATION_LOST);
        return;
    }
    switch (role)
    {
    case Role::None:
        if (!master) return; // the bytes of others
        setReg(regs->r_twdr, data);
        role = data & 1 ? Role::MasterReceives : Role::MasterSends;
        if (data & 1) report(ack ? READ_ADDRESS_ACK : READ_ADDRESS_NACK);
        else report(ack ? SEND_ADDRESS_ACK : SEND_ADDRESS_NACK);
        break;
    case Role::MasterSends:
        report(ack ? SEND_DATA_ACK : SEND_DATA_NACK);
        break;
    case Role::MasterReceives:
        setReg(regs->r_twdr, data);
        report(ack ? READ_DATA_ACK : READ_DATA_NACK);
        break;
    case Role::SlaveReceives:
        setReg(regs->r_twdr, data);
        if (ack) report(general ? GENERAL_RECEIVED_ACK : RECEIVED_ACK);
        else
        {
            report(general ? GENERAL_RECEIVED_NACK : RECEIVED_NACK);
            role = Role::None;
        }
        break;
    case Role::SlaveSends:
        if (ack && !lastByte) report(SENT_ACK);
        else
        {
            report(ack ? SENT_LAST_ACK : SENT_NACK);
            role = Role::None;
        }
        break;
    }
}

// Sets the status and TWINT. SCL stays low until the program clears it.
void Twi::report(uint8_t status)
{
    setReg(regs->r_twsr, status | (reg(regs->r_twsr) & 3));
    setControl(control() | TWINT);
    if (status == BUS_ERROR)
    {
        master = false;
        role = Role::None;
        sdaPull[CHIP] = sdaPull[DEVICE] = sclPull = false;
        connect();
    }
    else if (master || (slave() && status != STOPPED_AS_SLAVE))
        pullScl(true);
    interrupt.set(true);
}

// The program has cleared TWINT: on with it.
void Twi::resume()
{
    const uint8_t value = control();
    if (master)
    {
        if (value & TWSTO)
        {
            next = Next::Stop;
            startAfterStop = value & TWSTA;
            role = Role::None;
            pullSda(CHIP, true);
        }
        else if (value & TWSTA)
        {
            next = Next::Restart;
            role = Role::None;
            pullSda(CHIP, false);
        }
        else
        {
            next = Next::Bit;
            out = reg(regs->r_twdr);
            if (role == Role::MasterReceives && deviceTalks)
            {
                deviceData = 0xFF;
                tell(value & TWEA ? TWI_COND_READ | TWI_COND_ACK : TWI_COND_READ, 0);
                deviceSends = true;
            }
            putBit();
        }
        avr_cycle_timer_register(avr(), half(), onLowEnd, this);
        return;
    }
    // As a slave TWSTO only lets the lines go.
    if (value & TWSTO)
    {
        setControl(value & ~TWSTO);
        release();
        return;
    }
    if (role == Role::SlaveSends)
    {
        out = reg(regs->r_twdr);
        lastByte = !(value & TWEA);
        putBit();
    }
    if (value & TWSTA) requestStart();
    pullScl(false);
}

void Twi::release()
{
    avr_cycle_timer_cancel(avr(), onLowEnd, this);
    avr_cycle_timer_cancel(avr(), onHighEnd, this);
    avr_cycle_timer_cancel(avr(), onSecondHalf, this);
    avr_cycle_timer_cancel(avr(), onStart, this);
    master = lost = wantsStart = startAfterStop = deviceSends = false;
    role = Role::None;
    bits = 0;
    sdaPull[CHIP] = sdaPull[DEVICE] = sclPull = false;
    connect();
}

// -------------------------
// REGISTERS
// -------------------------

void onControlWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Twi &twi = *(Twi *)param;
    const uint8_t before = twi.control();
    const bool clears = value & TWINT;
    // TWINT is cleared by writing a 1, and TWWC only read.
    uint8_t now = (value & (TWEA | TWSTA | TWSTO | TWEN | TWIE)) | (before & (TWINT | TWWC));
    if (clears) now &= ~TWINT;
    avr_core_watch_write(avr, address, now);

    if (!(now & TWEN))
    {
        twi.setControl(now & ~(TWSTO | TWINT));
        cancelInterrupt(avr, &twi.regs->twi);
        twi.setReg(twi.regs->r_twsr, NO_STATE | (twi.reg(twi.regs->r_twsr) & 3));
        twi.release();
        twi.busy = false;
        return;
    }
    if (!(before & TWEN))
    {
        twi.connect();
        twi.sda = avr_ioport_level(twi.port, SDA);
        twi.scl = avr_ioport_level(twi.port, SCL);
    }
    if (!clears)
    {
        if (now & TWINT) twi.interrupt.set(true); // TWIE may have changed
        return;
    }
    cancelInterrupt(avr, &twi.regs->twi);
    now = twi.control();
    if (twi.master || twi.slave())
        twi.resume();
    else
    {
        if (now & TWSTO)
        {
            twi.setControl(now & ~TWSTO);
            twi.setReg(twi.regs->r_twsr, NO_STATE | (twi.reg(twi.regs->r_twsr) & 3));
        }
        twi.pullScl(false);
        if (now & TWSTA) twi.requestStart();
    }
}

void onDataWrite(avr_t *, avr_io_addr_t address, uint8_t value, void *param)
{
    Twi &twi = *(Twi *)param;
    if (!twi.flag())
    {
        twi.setControl(twi.control() | TWWC);
        return;
    }
    twi.setControl(twi.control() & ~TWWC);
    twi.setReg(address, value);
}

// Only the prescaler can be written.
void onStatusWrite(avr_t *, avr_io_addr_t address, uint8_t value, void *param)
{
    Twi &twi = *(Twi *)param;
    twi.setReg(address, (twi.reg(address) & 0xF8) | (value & 3));
}

// The answers of the device by messages.
void onMessage(avr_irq_t *, uint32_t value, void *param)
{
    Twi &twi = *(Twi *)param;
    avr_twi_msg_irq_t message;
    message.u.v = value;
    if (message.u.twi.msg & TWI_COND_ACK) twi.deviceAcks = message.u.twi.data & 1;
    if (message.u.twi.msg & TWI_COND_READ) twi.deviceData = message.u.twi.data;
}

// -------------------------
// THE PART OF THE CHIP
// -------------------------

// The looks at the lines have a parameter of their own, so that a sleep mode
// does not stop them with the rest.
void onReset(avr_io_t *io)
{
    Twi &twi = *(Twi *)io;
    avr_t *avr = io->avr;
    avr_cycle_timer_cancel(avr, onLook, &twi);
    twi.power.restart();
    twi.port = portOf(avr, 'C');
    twi.looking = twi.busy = twi.master = twi.lost = false;
    twi.deviceTalks = twi.deviceAcks = twi.deviceSends = false;
    twi.release();
    twi.sda = twi.scl = true;
    avr->data[twi.regs->r_twsr] = NO_STATE;
    avr->data[twi.regs->r_twdr] = 0xFF;
    avr->data[twi.regs->r_twar] = 0xFE;
    avr_irq_register_notify(twi.port->io.irq + SDA, onLine, &twi);
    avr_irq_register_notify(twi.port->io.irq + SCL, onLine, &twi);
    avr_irq_register_notify(io->irq + TWI_IRQ_INPUT, onMessage, &twi);
}

int onRequest(avr_io_t *io, uint32_t request, void *param)
{
    if (request == STOP_CLOCK && !strcmp(((StopClock *)param)->kind, io->kind))
        ((Twi *)io)->power.handle(io, *(StopClock *)param, {onSecondHalf, onStart, onLowEnd, onHighEnd});
    if (request == RELEASE) ((Released *)param)->emplace_back((Twi *)io);
    return -1;
}

const char *const IRQ_NAMES[TWI_IRQ_COUNT] = {"8<input", "32>output", "8>status"};

} // namespace

extern "C" uint32_t avr_twi_irq_msg(uint8_t msg, uint8_t addr, uint8_t data)
{
    avr_twi_msg_irq_t message = {};
    message.u.twi.msg = msg;
    message.u.twi.addr = addr;
    message.u.twi.data = data;
    return message.u.v;
}

extern "C" void avr_twi_init(avr_t *avr, avr_twi_t *regs)
{
    Twi *part = new Twi();
    Twi &twi = *part;
    twi.io.kind = TWI_KIND;
    twi.io.irq_names = const_cast<const char **>(IRQ_NAMES);
    twi.io.reset = onReset;
    twi.io.ioctl = onRequest;
    twi.regs = regs;
    avr_register_io(avr, &twi.io);
    avr_register_vector(avr, &regs->twi);
    twi.interrupt.attach(avr, &regs->twi);
    avr_io_setirqs(&twi.io, AVR_IOCTL_TWI_GETIRQ(regs->name), TWI_IRQ_COUNT, nullptr);

    avr_register_io_write(avr, regs->r_twcr, onControlWrite, &twi);
    avr_register_io_write(avr, regs->r_twdr, onDataWrite, &twi);
    avr_register_io_write(avr, regs->r_twsr, onStatusWrite, &twi);
}
