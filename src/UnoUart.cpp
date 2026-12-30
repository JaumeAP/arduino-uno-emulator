// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The serial port of the ATmega328P, bit by bit on its two pins, as its
// datasheet tells: it takes the place of simavr's avr_uart.c, which moves whole
// bytes. simavr makes it itself, by calling avr_uart_init(). It has neither the
// synchronous mode nor that of SPI master.
#include <cstring>

#include <avr_uart.h>

#include "UnoParts.h"

// The bits of UCSR0A, UCSR0B and UCSR0C
static constexpr uint8_t MPCM = 1 << 0, U2X = 1 << 1, UPE = 1 << 2, DOR = 1 << 3, FE = 1 << 4, UDRE = 1 << 5,
                         TXC = 1 << 6;
static constexpr uint8_t TXB8 = 1 << 0, RXB8 = 1 << 1, UCSZ2 = 1 << 2, TXEN = 1 << 3, RXEN = 1 << 4;
static constexpr uint8_t USBS = 1 << 3, UPM0 = 1 << 4, UPM1 = 1 << 5;
static constexpr int RXD = 0, TXD = 1; // of port D

namespace
{

struct Uart
{
    avr_io_t io; // first, so that simavr's pointer to it is one to the port
    avr_uart_t *regs;
    avr_ioport_t *port;
    LastingInterrupt ready, received; // UDRE and RXC
    bool stopped;

    // The transmitter: what waits, and the bits that are going out.
    bool waiting, sending;
    uint16_t next, frameData;
    uint32_t frame;
    int bit, length;

    // The receiver. Each bit is what two of three looks at its middle say.
    struct Received
    {
        uint16_t data;
        uint8_t errors; // the bits of UCSR0A
    };
    Received buffer[3]; // the third is still in the shift register
    int count;
    avr_cycle_count_t samplingStart;
    bool receiving, lost;
    int bitIn, looks, high;
    uint32_t bitsIn;

    avr_t *avr() const { return io.avr; }
    uint8_t a() const { return avr()->data[regs->r_ucsra]; }
    uint8_t b() const { return avr()->data[regs->r_ucsrb]; }
    uint8_t c() const { return avr()->data[regs->r_ucsrc]; }
    void setA(uint8_t value) const { avr_core_watch_write(avr(), regs->r_ucsra, value); }

    int samples() const { return a() & U2X ? 8 : 16; } // of each bit
    avr_cycle_count_t sampleCycles() const
    {
        return 1 + avr_regbit_get(avr(), regs->ubrrl) + ((uint32_t)avr_regbit_get(avr(), regs->ubrrh) << 8);
    }
    int dataBits() const { return b() & UCSZ2 ? 9 : 5 + ((c() >> 1) & 3); }
    bool parity() const { return c() & UPM1; }
    bool parityOf(uint32_t bits) const
    {
        bool odd = c() & UPM0;
        for (; bits; bits &= bits - 1) odd = !odd;
        return odd;
    }

    void send(uint16_t data);
    void line(bool level) { avr_ioport_override(port, 0, TXD, true, level); }
    avr_cycle_count_t endOfBit(avr_cycle_count_t when);
    void releaseTransmitter();

    void startBit();
    avr_cycle_count_t look(avr_cycle_count_t when);
    void frameEnd(bool stop);
    void take(Received got);
    void showFirst();
    void stopReceiving();
};

// -------------------------
// TRANSMITTER
// -------------------------

avr_cycle_count_t onBitOut(avr_t *, avr_cycle_count_t when, void *param) { return ((Uart *)param)->endOfBit(when); }

void Uart::send(uint16_t data)
{
    const int bits = dataBits();
    frameData = data & ((1 << bits) - 1);
    frame = frameData << 1; // after the start bit
    length = 1 + bits;
    if (parity()) frame |= (uint32_t)parityOf(frameData) << length++;
    for (int stops = c() & USBS ? 2 : 1; stops > 0; stops--) frame |= 1u << length++;
    bit = 0;
    sending = true;
    line(false);
}

avr_cycle_count_t Uart::endOfBit(avr_cycle_count_t when)
{
    const avr_cycle_count_t end = when + samples() * sampleCycles();
    if (++bit < length)
    {
        line((frame >> bit) & 1);
        return end;
    }
    sending = false;
    avr_raise_irq(io.irq + UART_IRQ_OUTPUT, frameData);
    if (waiting)
    {
        waiting = false;
        send(next);
        ready.set(true);
        return end;
    }
    avr_raise_interrupt(avr(), &regs->txc);
    if (!(b() & TXEN)) releaseTransmitter();
    return 0;
}

void Uart::releaseTransmitter()
{
    avr_ioport_override(port, 0, TXD, false, true);
    avr_ioport_force(port, TXD, 0);
}

void onDataWrite(avr_t *avr, avr_io_addr_t, uint8_t value, void *param)
{
    Uart &uart = *(Uart *)param;
    if (!(uart.b() & TXEN) || uart.waiting) return;
    const uint16_t data = value | (uart.b() & TXB8 ? 0x100 : 0);
    if (uart.sending)
    {
        uart.next = data;
        uart.waiting = true;
        uart.ready.set(false);
        return;
    }
    uart.send(data);
    avr_cycle_timer_register(avr, uart.samples() * uart.sampleCycles(), onBitOut, &uart);
}

// -------------------------
// RECEIVER
// -------------------------

avr_cycle_count_t onLook(avr_t *, avr_cycle_count_t when, void *param) { return ((Uart *)param)->look(when); }

void onReceivePin(avr_irq_t *irq, uint32_t value, void *param)
{
    Uart &uart = *(Uart *)param;
    if (irq->value && !value && !uart.stopped && !uart.receiving && (uart.b() & RXEN)) uart.startBit();
}

void Uart::startBit()
{
    receiving = true;
    bitIn = looks = high = 0;
    bitsIn = 0;
    // Seen at the next sample, which is the first; the looks are at the 8th, 9th
    // and 10th of 16, or at the 4th, 5th and 6th of 8.
    const avr_cycle_count_t sample = sampleCycles();
    const avr_cycle_count_t toNext = sample - (avr()->cycle - samplingStart) % sample;
    avr_cycle_timer_register(avr(), toNext + (samples() / 2 - 1) * sample, onLook, this);
}

avr_cycle_count_t Uart::look(avr_cycle_count_t when)
{
    high += avr_ioport_level(port, RXD);
    if (++looks < 3) return when + sampleCycles();
    const bool level = high >= 2;
    looks = high = 0;

    if (bitIn == 0)
    {
        if (level) // only noise
        {
            receiving = false;
            return 0;
        }
        // What was still waiting for a place in the buffer is written over.
        if (count == 3)
        {
            count = 2;
            lost = true;
        }
    }
    else if (bitIn <= dataBits() + parity()) bitsIn |= (uint32_t)level << (bitIn - 1);
    else
    {
        receiving = false; // the next start bit can come from here on
        frameEnd(level);
        return 0;
    }
    bitIn++;
    return when + (samples() - 2) * sampleCycles();
}

void Uart::frameEnd(bool stop)
{
    const int bits = dataBits();
    Received got = {(uint16_t)(bitsIn & ((1 << bits) - 1)), 0};
    if (!stop) got.errors |= FE;
    if (parity() && ((bitsIn >> bits) & 1) != parityOf(got.data)) got.errors |= UPE;
    // With several chips on the line, only the frames with an address count.
    if ((a() & MPCM) && !(bits == 9 ? got.data >> 8 : stop)) return;
    take(got);
}

void Uart::take(Received got)
{
    if (lost) got.errors |= DOR;
    lost = false;
    if (count == 3) count = 2;
    buffer[count++] = got;
    showFirst();
}

// The flags go with the byte that is read next.
void Uart::showFirst()
{
    if (count)
    {
        setA((a() & ~(FE | DOR | UPE)) | buffer[0].errors);
        avr_core_watch_write(avr(), regs->r_ucsrb, (b() & ~RXB8) | (buffer[0].data >> 8 ? RXB8 : 0));
    }
    else setA(a() & ~(FE | DOR | UPE));
    received.set(count);
}

void Uart::stopReceiving()
{
    avr_cycle_timer_cancel(avr(), onLook, this);
    receiving = lost = false;
    count = 0;
    showFirst();
    avr_ioport_force(port, RXD, 0);
}

uint8_t onDataRead(avr_t *avr, avr_io_addr_t address, void *param)
{
    Uart &uart = *(Uart *)param;
    if (uart.count && !uart.stopped)
    {
        avr->data[address] = uart.buffer[0].data;
        uart.buffer[0] = uart.buffer[1];
        uart.buffer[1] = uart.buffer[2];
        uart.count--;
        uart.showFirst();
    }
    return avr_core_watch_read(avr, address);
}

// A whole byte, for who has no waveform.
void onByteIn(avr_irq_t *, uint32_t value, void *param)
{
    Uart &uart = *(Uart *)param;
    if (!uart.stopped && (uart.b() & RXEN))
        uart.take({(uint16_t)(value & 0x1FF), (uint8_t)(value & UART_INPUT_FE ? FE : 0)});
}

// -------------------------
// REGISTERS
// -------------------------

void onStatusWrite(avr_t *avr, avr_io_addr_t, uint8_t value, void *param)
{
    Uart &uart = *(Uart *)param;
    uart.setA((uart.a() & ~(U2X | MPCM)) | (value & (U2X | MPCM)));
    if (value & TXC) cancelInterrupt(avr, &uart.regs->txc);
}

void onControlWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Uart &uart = *(Uart *)param;
    const uint8_t before = uart.b();
    avr_core_watch_write(avr, address, (value & ~RXB8) | (before & RXB8));
    if (value & ~before & RXEN) avr_ioport_force(uart.port, RXD, -1);
    if (before & ~value & RXEN) uart.stopReceiving();
    if ((value & ~before & TXEN) && !uart.sending)
    {
        uart.line(true);
        avr_ioport_force(uart.port, TXD, 1);
    }
    // What is on its way still goes out.
    if ((before & ~value & TXEN) && !uart.sending) uart.releaseTransmitter();

    // An interrupt switched on with its flag already up comes at once.
    if (uart.a() & UDRE) uart.ready.set(true);
    if (uart.count) uart.received.set(true);
    if (uart.a() & TXC) avr_raise_interrupt(avr, &uart.regs->txc);
}

void onDividerWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    avr_core_watch_write(avr, address, value);
    ((Uart *)param)->samplingStart = avr->cycle;
}

// -------------------------
// THE PART OF THE CHIP
// -------------------------

void onReset(avr_io_t *io)
{
    Uart &uart = *(Uart *)io;
    avr_t *avr = io->avr;
    avr_cycle_timer_cancel(avr, onBitOut, &uart);
    avr_cycle_timer_cancel(avr, onLook, &uart);
    uart.port = portOf(avr, 'D');
    uart.stopped = uart.waiting = uart.sending = uart.receiving = uart.lost = false;
    uart.count = 0;
    uart.samplingStart = 0;
    avr->data[uart.regs->r_ucsra] = UDRE;
    avr->data[uart.regs->r_ucsrc] = 3 << 1; // 8 bits
    avr_irq_register_notify(uart.port->io.irq + RXD, onReceivePin, &uart);
    avr_irq_register_notify(io->irq + UART_IRQ_INPUT, onByteIn, &uart);
}

int onRequest(avr_io_t *io, uint32_t request, void *param)
{
    if (request == STOP_CLOCK && !strcmp(((StopClock *)param)->kind, io->kind))
        ((Uart *)io)->stopped = ((StopClock *)param)->stopped;
    if (request == RELEASE) ((Released *)param)->emplace_back((Uart *)io);
    return -1;
}

const char *const IRQ_NAMES[UART_IRQ_COUNT] = {"8<in", "8>out", ">xon", ">xoff"};

} // namespace

extern "C" void avr_uart_init(avr_t *avr, avr_uart_t *regs)
{
    Uart *uart = new Uart();
    uart->io.kind = UART_KIND;
    uart->io.irq_names = const_cast<const char **>(IRQ_NAMES);
    uart->io.reset = onReset;
    uart->io.ioctl = onRequest;
    uart->regs = regs;
    avr_register_io(avr, &uart->io);
    avr_register_vector(avr, &regs->rxc);
    avr_register_vector(avr, &regs->txc);
    avr_register_vector(avr, &regs->udrc);
    uart->received.attach(avr, &regs->rxc);
    uart->ready.attach(avr, &regs->udrc);
    avr_io_setirqs(&uart->io, AVR_IOCTL_UART_GETIRQ(regs->name), UART_IRQ_COUNT, nullptr);

    avr_register_io_write(avr, regs->r_udr, onDataWrite, uart);
    avr_register_io_read(avr, regs->r_udr, onDataRead, uart);
    avr_register_io_write(avr, regs->r_ucsra, onStatusWrite, uart);
    avr_register_io_write(avr, regs->r_ucsrb, onControlWrite, uart);
    avr_register_io_write(avr, regs->ubrrl.reg, onDividerWrite, uart);
}
