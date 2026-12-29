// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEmulator.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include <avr_adc.h>
#include <avr_ioport.h>
#include <avr_uart.h>
#include <sim_elf.h>
#include <sim_hex.h>

// ATmega328P data space
static constexpr avr_io_addr_t TIFR0_ADDRESS = 0x35, TIFR2_ADDRESS = 0x37;
static constexpr avr_io_addr_t UCSR0A_ADDRESS = 0xC0, UBRR0L_ADDRESS = 0xC4;
static constexpr uint16_t RAM_START = 0x100, RAM_END = 0x8FF;
static constexpr uint8_t UNTOUCHED = 0xC5;

struct PinPlace
{
    char port;
    int bit;
    uint16_t pin, ddr, output; // the addresses of its registers
};

static PinPlace placeOf(int pin)
{
    if (pin < 0 || pin > 19) throw std::out_of_range("the UNO has pins 0 to 19");
    if (pin < 8) return {'D', pin, 0x29, 0x2A, 0x2B};
    if (pin < 14) return {'B', pin - 8, 0x23, 0x24, 0x25};
    return {'C', pin - 14, 0x26, 0x27, 0x28};
}

DEFINE_FIFO(avr_int_vector_p, avr_int_pending);

// simavr leaves a cleared interrupt in its queue of 64, where each new edge
// of a noise burst adds another one, until the burst pushes out interrupts
// that are still due. This replaces its handler for a write to the flags of
// a timer with one that takes the interrupt out of the queue.
static void onTimerFlagWrite(avr_t *mcu, avr_io_addr_t address, uint8_t value, void *)
{
    for (int i = 0; i < mcu->interrupts.vector_count; i++)
    {
        avr_int_vector_t *vector = mcu->interrupts.vector[i];
        if (vector->raised.reg == address && ((value >> vector->raised.bit) & 1))
        {
            avr_clear_interrupt(mcu, vector);
            avr_int_pending_t &queue = mcu->interrupts.pending;
            for (int left = avr_int_pending_get_read_size(&queue); left > 0; left--)
            {
                avr_int_vector_t *queued = avr_int_pending_read(&queue);
                if (queued != vector) avr_int_pending_write(&queue, queued);
            }
        }
    }
}

static void onlyErrors(avr_t *, const int level, const char *format, va_list arguments)
{
    if (level == LOG_ERROR) vfprintf(stderr, format, arguments);
}

// simavr would wait in real time.
static void doNotWait(avr_t *, avr_cycle_count_t) {}

// Whether the file is whole Intel HEX with some data in it. simavr ends the
// program on a file it cannot use, and loads a damaged one up to the damage.
static bool isWholeHex(const std::string &path)
{
    std::ifstream file(path);
    std::string line;
    bool hasData = false, ended = false;
    while (std::getline(file, line))
    {
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        if (line.empty()) continue;
        // ':', then length, address, type, data and checksum, two digits a byte
        if (line[0] != ':' || line.size() < 11 || line.size() % 2 == 0 ||
            line.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return false;
        const auto byte = [&](size_t i) { return std::stoi(line.substr(1 + 2 * i, 2), nullptr, 16); };
        const size_t bytes = (line.size() - 1) / 2;
        if (bytes != (size_t)byte(0) + 5) return false;
        int sum = 0;
        for (size_t i = 0; i < bytes; i++) sum += byte(i);
        if (sum & 0xFF) return false;
        ended = byte(3) == 1;
        if (byte(3) == 0 && byte(0) > 0) hasData = true;
    }
    return hasData && ended;
}

UnoEmulator::UnoEmulator(const std::string &hexFile)
{
    // simavr ends the whole program if it cannot read the file.
    if (hexFile.size() < 4 || hexFile.substr(hexFile.size() - 4) != ".hex" || !isWholeHex(hexFile))
        throw std::runtime_error("not a .hex file: " + hexFile);

    driven.fill(-1);
    avr_global_logger_set(onlyErrors);
    elf_firmware_t firmware = {};
    strcpy(firmware.mmcu, "atmega328p");
    firmware.frequency = CPU_HZ;
    firmware.vcc = firmware.avcc = firmware.aref = 5000;
    sim_setup_firmware(hexFile.c_str(), 0, &firmware, "UnoEmulator");

    avr = avr_make_mcu_by_name("atmega328p");
    avr_init(avr);
    avr_load_firmware(avr, &firmware);
    memset(avr->data + RAM_START, UNTOUCHED, RAM_END - RAM_START + 1);
    avr->run_cycle_limit = 1; // one instruction at a time
    avr->sleep = doNotWait;

    uint32_t uartFlags = 0;
    avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &uartFlags);
    uartFlags &= ~(AVR_UART_FLAG_STDIO | AVR_UART_FLAG_POLL_SLEEP);
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &uartFlags);
    for (avr_io_addr_t flags = TIFR0_ADDRESS; flags <= TIFR2_ADDRESS; flags++)
        avr->io[AVR_DATA_TO_IO(flags)].w.c = onTimerFlagWrite;

    avr_irq_t *uart = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), 0);
    avr_irq_register_notify(uart + UART_IRQ_OUTPUT, onSerialByte, this);
    avr_irq_register_notify(uart + UART_IRQ_OUT_XON, onSerialReady, this);
    avr_irq_register_notify(uart + UART_IRQ_OUT_XOFF, onSerialFull, this);
}

UnoEmulator::~UnoEmulator()
{
    avr_terminate(avr);
    free(avr);
}

bool UnoEmulator::runUntil(double end)
{
    while (seconds() < end)
    {
        if (avr->pc == 0 && !atStart) started();
        atStart = avr->pc == 0;

        const avr_cycle_count_t before = avr->cycle;
        const int state = avr_run(avr);
        // simavr sets its clock back to zero in a restart, and forgets the
        // events.
        if (avr->cycle < before)
        {
            avr->cycle = before;
            atStart = false;
        }
        watchInterrupts();
        if (state == cpu_Done || state == cpu_Crashed || state == cpu_Stopped) return false;
    }
    return true;
}

void UnoEmulator::started()
{
    starts++;
    if (hung) memcpy(avr->flash + hungAt, replaced, 2);
    hung = false;
    measuringOff = false;
    toSend.clear();

    for (Scheduled &scheduled : events) schedule(scheduled);
    // The restart also cleared the pins, and simavr ignores a level it
    // believes is already there.
    for (int pin = 0; pin < (int)driven.size(); pin++)
        if (driven[pin] >= 0 && this->pin(pin) != (bool)driven[pin])
        {
            avr_raise_irq(pinIrq(pin), !driven[pin]);
            avr_raise_irq(pinIrq(pin), driven[pin]);
        }
    if (startCallback) startCallback();
}

// -------------------------
// EVENTS
// -------------------------

void UnoEmulator::at(double time, Event event)
{
    events.remove_if([](const Scheduled &scheduled) { return !scheduled.event; });
    events.push_back({this, std::move(event), (avr_cycle_count_t)(time * CPU_HZ)});
    schedule(events.back());
}

void UnoEmulator::schedule(Scheduled &scheduled)
{
    if (!scheduled.event) return;
    const avr_cycle_count_t wait = scheduled.next > avr->cycle ? scheduled.next - avr->cycle : 1;
    avr_cycle_timer_register(avr, wait, onEvent, &scheduled);
}

avr_cycle_count_t UnoEmulator::onEvent(avr_t *, avr_cycle_count_t when, void *param)
{
    Scheduled &scheduled = *(Scheduled *)param;
    const double next = scheduled.event((double)when / CPU_HZ);
    if (next < 0)
    {
        scheduled.event = nullptr;
        return 0;
    }
    scheduled.next = std::max<avr_cycle_count_t>(when + 1, (avr_cycle_count_t)llround(next * CPU_HZ));
    return scheduled.next;
}

// -------------------------
// PINS
// -------------------------

avr_irq_t *UnoEmulator::pinIrq(int pin) const
{
    const PinPlace place = placeOf(pin);
    return avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ(place.port), place.bit);
}

void UnoEmulator::setPin(int pin, bool high)
{
    const PinPlace place = placeOf(pin);
    driven[pin] = high;

    // So that a pull-up switched on does not move it.
    avr_ioport_external_t external = {};
    external.name = place.port;
    const int first = pin - place.bit;
    for (int bit = 0; bit < 8 && first + bit < (int)driven.size(); bit++)
        if (driven[first + bit] >= 0 && placeOf(first + bit).port == place.port)
        {
            external.mask |= 1 << bit;
            external.value |= driven[first + bit] << bit;
        }
    avr_ioctl(avr, AVR_IOCTL_IOPORT_SET_EXTERNAL(place.port), &external);
    avr_raise_irq(pinIrq(pin), high);
}

bool UnoEmulator::pin(int pin) const
{
    const PinPlace place = placeOf(pin);
    return (avr->data[isOutput(pin) ? place.output : place.pin] >> place.bit) & 1;
}

bool UnoEmulator::isOutput(int pin) const
{
    const PinPlace place = placeOf(pin);
    return (avr->data[place.ddr] >> place.bit) & 1;
}

bool UnoEmulator::hasPullUp(int pin) const
{
    const PinPlace place = placeOf(pin);
    return !isOutput(pin) && ((avr->data[place.output] >> place.bit) & 1);
}

void UnoEmulator::onPin(int pin, std::function<void(bool)> callback)
{
    pinWatches.push_back({std::move(callback)});
    avr_irq_register_notify(
        pinIrq(pin),
        [](avr_irq_t *, uint32_t value, void *param) { ((PinWatch *)param)->callback(value & 0xFF); },
        &pinWatches.back());
}

void UnoEmulator::setAnalog(int input, double volts)
{
    if (input < 0 || input > 5) throw std::out_of_range("the UNO has analog inputs 0 to 5");
    avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + input), (uint32_t)lround(volts * 1000));
}

// -------------------------
// SERIAL PORT
// -------------------------

void UnoEmulator::onSerialByte(avr_irq_t *, uint32_t value, void *param)
{
    UnoEmulator &board = *(UnoEmulator *)param;
    if (board.serialCallback) board.serialCallback((uint8_t)value);
}

void UnoEmulator::onSerialReady(avr_irq_t *, uint32_t value, void *param)
{
    if (!value) return;
    ((UnoEmulator *)param)->serialReady = true;
    ((UnoEmulator *)param)->flushSerial();
}

void UnoEmulator::onSerialFull(avr_irq_t *, uint32_t value, void *param)
{
    if (value) ((UnoEmulator *)param)->serialReady = false;
}

void UnoEmulator::sendSerial(const std::string &bytes)
{
    toSend.insert(toSend.end(), bytes.begin(), bytes.end());
    flushSerial();
}

void UnoEmulator::flushSerial()
{
    if (flushing) return;
    flushing = true;
    avr_irq_t *input = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
    while (serialReady && !toSend.empty())
    {
        const uint8_t byte = toSend.front();
        toSend.pop_front();
        avr_raise_irq(input, byte);
    }
    flushing = false;
}

double UnoEmulator::baudRate() const
{
    const int divider = avr->data[UBRR0L_ADDRESS] | (avr->data[UBRR0L_ADDRESS + 1] & 0x0F) << 8;
    const bool doubleSpeed = avr->data[UCSR0A_ADDRESS] & 2;
    return (double)CPU_HZ / (doubleSpeed ? 8 : 16) / (divider + 1);
}

// -------------------------
// FAULTS AND MEASUREMENTS
// -------------------------

void UnoEmulator::hang()
{
    if (hung) return;
    static const uint8_t JUMP_TO_ITSELF[2] = {0xFF, 0xCF};
    hung = true;
    hungAt = avr->pc;
    memcpy(replaced, avr->flash + hungAt, 2);
    memcpy(avr->flash + hungAt, JUMP_TO_ITSELF, 2);
}

void UnoEmulator::write(uint16_t address, uint8_t value)
{
    avr_core_watch_write(avr, address, value);
}

int UnoEmulator::untouchedRam() const
{
    int longest = 0, run = 0;
    for (int address = RAM_START; address <= RAM_END; address++)
    {
        run = avr->data[address] == UNTOUCHED ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    return longest;
}

void UnoEmulator::watchInterrupts()
{
    const bool nowOff = !avr->sreg[S_I];
    if (nowOff && !off) offSince = avr->cycle;
    if (!nowOff && off && measuringOff)
        longestOffUs = std::max(longestOffUs, (double)(avr->cycle - offSince) / (CPU_HZ / 1e6));
    off = nowOff;
}
