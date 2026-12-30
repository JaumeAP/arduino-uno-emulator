// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoClocks.h"

#include <cstring>
#include <iterator>

#include <sim_cycle_timers.h>
#include <sim_io.h>

#include "Atmega328p.h"
#include "UnoParts.h"

using namespace m328p;

static constexpr const char *KINDS[UnoClocks::PARTS] = {TIMER_KIND, TIMER2_KIND, UART_KIND, SPI_KIND,
                                                     TWI_KIND,   "adc",       "ac",      "eeprom"};

// What each bit of PRR stops: a part, or a timer, which looks at PRR itself.
struct Power
{
    uint8_t bit; // of PRR
    UnoClocks::Part part;
    std::vector<avr_io_addr_t> registers;
};
static const Power POWERS[] = {
    {PRADC, UnoClocks::ADC, {0x78, 0x79, 0x7A, 0x7C}},
    {PRUSART0, UnoClocks::UART, {0xC0, 0xC1, 0xC2, 0xC4, 0xC5, 0xC6}},
    {PRSPI, UnoClocks::SPI, {0x4C, 0x4D, 0x4E}},
    {PRTWI, UnoClocks::TWI, {0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD}},
    {PRTIM0, UnoClocks::PARTS, {0x44, 0x45, 0x46, 0x47, 0x48, 0x6E}},
    {PRTIM1, UnoClocks::PARTS, {0x6F, 0x80, 0x81, 0x82, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B}},
    {PRTIM2, UnoClocks::PARTS, {0x70, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4}},
};

void UnoClocks::attach(avr_t *chip)
{
    avr = chip;
    avr_irq_register_notify(avr_iomem_getirq(avr, PRR, nullptr, AVR_IOMEM_IRQ_ALL), onPowerReduction, this);
}

void UnoClocks::restart()
{
    while (!closed.empty()) open(closed.begin()->first);
    stopped = {};
    for (std::vector<Pending> &actions : pending) actions.clear();
}

void UnoClocks::wakeUp()
{
    for (int part = 0; part < PARTS; part++) start((Part)part, ASLEEP);
}

void UnoClocks::onPowerReduction(avr_irq_t *, uint32_t value, void *param)
{
    UnoClocks &clocks = *(UnoClocks *)param;
    for (const Power &power : POWERS)
    {
        const bool off = value & power.bit;
        for (avr_io_addr_t address : power.registers)
            if (off) clocks.close(address);
            else clocks.open(address);
        if (power.part == PARTS) continue;
        if (off) clocks.stop(power.part, POWER);
        else clocks.start(power.part, POWER);
    }
}

// -------------------------
// THE CLOCKS
// -------------------------

static bool isKind(const avr_t *avr, const void *param, const char *kind)
{
    for (const avr_io_t *part = avr->io_port; part; part = part->next)
        if (part == param) return !strcmp(part->kind, kind);
    return false;
}

void UnoClocks::stop(Part part, Reason reason)
{
    const bool ran = !stopped[part];
    stopped[part] |= reason;
    if (!ran) return;
    since[part] = avr->cycle;
    // simavr's parts cannot stop: their timers are taken from them. Ours stop
    // theirs when told.
    for (const avr_cycle_timer_slot_t *slot = avr->cycle_timers.timer; part >= ADC && slot; slot = slot->next)
        if (isKind(avr, slot->param, KINDS[part])) pending[part].push_back({slot->timer, slot->param, slot->when});
    for (const Pending &action : pending[part]) avr_cycle_timer_cancel(avr, action.action, action.param);
    StopClock request = {KINDS[part], true};
    avr_ioctl(avr, STOP_CLOCK, &request);
}

void UnoClocks::start(Part part, Reason reason)
{
    if (!(stopped[part] & reason)) return;
    stopped[part] &= ~reason;
    if (stopped[part]) return;
    StopClock request = {KINDS[part], false};
    avr_ioctl(avr, STOP_CLOCK, &request);
    // The EEPROM has its own oscillator: what it has to tell only waited.
    const avr_cycle_count_t shift = part == EEPROM ? 0 : avr->cycle - since[part];
    for (const Pending &action : pending[part])
    {
        const avr_cycle_count_t when = action.cycle + shift;
        avr_cycle_timer_register(avr, when > avr->cycle ? when - avr->cycle : 1, action.action, action.param);
    }
    pending[part].clear();
}

// -------------------------
// THE REGISTERS
// -------------------------

// Nothing is written, and a read shows the last value without doing anything.
void UnoClocks::close(avr_io_addr_t address)
{
    if (closed.count(address)) return;
    auto &io = avr->io[AVR_DATA_TO_IO(address)];
    closed[address] = {io.r.c, io.r.param, io.w.c, io.w.param};
    io.r.c = nullptr;
    io.w.c = [](avr_t *, avr_io_addr_t, uint8_t, void *) {};
}

void UnoClocks::open(avr_io_addr_t address)
{
    const auto found = closed.find(address);
    if (found == closed.end()) return;
    auto &io = avr->io[AVR_DATA_TO_IO(address)];
    io.r.c = found->second.read;
    io.r.param = found->second.readParam;
    io.w.c = found->second.write;
    io.w.param = found->second.writeParam;
    closed.erase(found);
}
