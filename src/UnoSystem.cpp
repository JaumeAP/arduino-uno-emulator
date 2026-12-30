// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoSystem.h"

#include <cmath>
#include <cstring>
#include <vector>

#include <avr_ioport.h>
#include <avr_watchdog.h>
#include <sim_cycle_timers.h>
#include <sim_io.h>

#include "Atmega328p.h"
#include "UnoParts.h"

using namespace m328p;

// The bits of CLKPR, and of MCUCR
static constexpr uint8_t CLKPCE = 0x80, CLKPS = 0x0F;
static constexpr uint8_t IVCE = 0x01, IVSEL = 0x02, KEPT = 0x70; // PUD, BODSE and BODS
static constexpr avr_io_addr_t PINC = 0x26, PIND = 0x29;
// The delays of CLKPR and IVCE, and longer than any of them
static constexpr int CHANGE_CYCLES = 4, SHORT_TIMER = 8;

void UnoSystem::attach(avr_t *chip)
{
    avr = chip;
    const auto takeWrite = [&](avr_io_addr_t address, avr_io_write_t write) {
        auto &slot = avr->io[AVR_DATA_TO_IO(address)].w;
        slot.c = write;
        slot.param = this;
    };
    takeWrite(CLKPR, onPrescaler);
    takeWrite(MCUCR, onControl);
    // ADC0D to ADC5D are PC0 to PC5, and AIN0D and AIN1D are PD6 and PD7.
    inputs[0] = {nullptr, nullptr, DIDR0, 0x3F, 0};
    inputs[1] = {nullptr, nullptr, DIDR1, 0x03, 6};
    const avr_io_addr_t pins[2] = {PINC, PIND};
    for (int i = 0; i < 2; i++)
    {
        auto &slot = avr->io[AVR_DATA_TO_IO(pins[i])].r;
        inputs[i].read = slot.c;
        inputs[i].param = slot.param;
        slot.c = onInput;
        slot.param = &inputs[i];
    }
}

void UnoSystem::restart()
{
    setClock(ppm, 1);
    refreshPorts(); // PUD is 0 again
}

void UnoSystem::setClockError(double error) { setClock(error, divisor); }

// The watchdog and the EEPROM have clocks of their own: what they have left
// lasts the same time, in another number of cycles.
void UnoSystem::setClock(double error, int by)
{
    const double before = clock.rate();
    ppm = error;
    divisor = by;
    const double after = UNO_CPU_HZ * (1 + ppm / 1e6) / divisor;
    if (after == before) return;
    clock.setRate(avr->cycle, after);
    avr->frequency = (uint32_t)std::lround(after);

    struct Running
    {
        avr_cycle_timer_t timer;
        void *param;
        avr_cycle_count_t left;
    };
    std::vector<Running> running;
    for (avr_io_t *part = avr->io_port; part; part = part->next)
    {
        const bool watchdog = !strcmp(part->kind, "watchdog");
        if (!watchdog && strcmp(part->kind, "eeprom")) continue;
        if (watchdog)
        {
            avr_watchdog_t *dog = (avr_watchdog_t *)part;
            dog->cycle_count = (avr_cycle_count_t)std::llround(dog->cycle_count * (after / before));
        }
        for (avr_cycle_timer_slot_t *slot = avr->cycle_timers.timer; slot; slot = slot->next)
            if (slot->param == part && slot->when > avr->cycle + SHORT_TIMER)
                running.push_back({slot->timer, slot->param, slot->when - avr->cycle});
    }
    for (const Running &r : running)
        avr_cycle_timer_register(avr, (avr_cycle_count_t)std::llround(r.left * (after / before)), r.timer, r.param);
    events.reschedule();
}

// A port tells its pins again when PORT is written.
void UnoSystem::refreshPorts()
{
    for (char name : {'B', 'C', 'D'})
    {
        avr_ioport_t *port = portOf(avr, name);
        port->pud = AVR_IO_REGBIT(MCUCR, 4);
        if (name != 'B') // the analog pins, and those of the comparator
        {
            port->r_didr = name == 'C' ? DIDR0 : DIDR1;
            port->didr_mask = name == 'C' ? 0x3F : 0x03;
            port->didr_shift = name == 'C' ? 0 : 6;
        }
        const auto &write = avr->io[AVR_DATA_TO_IO(port->r_port)].w;
        write.c(avr, port->r_port, avr->data[port->r_port], write.param);
    }
}

// CLKPCE is taken only with the rest at 0, and lets CLKPS be written for four
// cycles. The values past 8 (divide by 256) are reserved.
void UnoSystem::onPrescaler(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    UnoSystem &system = *(UnoSystem *)param;
    const uint8_t before = avr->data[address];
    if (value == CLKPCE)
    {
        if (before & CLKPCE) return;
        avr_core_watch_write(avr, address, before | CLKPCE);
        avr_cycle_timer_register(avr, CHANGE_CYCLES, endPrescalerChange, param);
    }
    else if ((before & CLKPCE) && !(value & CLKPCE) && (value & CLKPS) <= 8)
    {
        avr_cycle_timer_cancel(avr, endPrescalerChange, param);
        avr_core_watch_write(avr, address, value & CLKPS);
        system.setClock(system.ppm, 1 << (value & CLKPS));
    }
}

avr_cycle_count_t UnoSystem::endPrescalerChange(avr_t *avr, avr_cycle_count_t, void *)
{
    avr_core_watch_write(avr, CLKPR, avr->data[CLKPR] & ~CLKPCE);
    return 0;
}

// IVSEL is written within four cycles of IVCE, with the interrupts held.
void UnoSystem::onControl(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    UnoSystem &system = *(UnoSystem *)param;
    const uint8_t before = avr->data[address];
    uint8_t after = (value & KEPT) | (before & (IVSEL | IVCE));
    if ((before & IVCE) && !(value & IVCE))
    {
        after = value & (KEPT | IVSEL);
        avr_cycle_timer_cancel(avr, endVectorChange, param);
    }
    else if (!(before & IVCE) && (value & IVCE))
    {
        after |= IVCE;
        avr_cycle_timer_register(avr, CHANGE_CYCLES, endVectorChange, param);
        if (avr->sreg[S_I]) avr->interrupt_state = -2; // this instruction, and the two that follow
    }
    avr_core_watch_write(avr, address, after);
    if ((before ^ after) & 0x10) system.refreshPorts();
}

avr_cycle_count_t UnoSystem::endVectorChange(avr_t *avr, avr_cycle_count_t, void *)
{
    avr_core_watch_write(avr, MCUCR, avr->data[MCUCR] & ~IVCE);
    return 0;
}

// A digital input that is turned off reads as 0.
uint8_t UnoSystem::onInput(avr_t *avr, avr_io_addr_t address, void *param)
{
    const Input &input = *(const Input *)param;
    const uint8_t value = input.read(avr, address, input.param);
    const uint8_t off = (avr->data[input.disable] & input.mask) << input.shift;
    avr->data[address] = value & ~off;
    return value & ~off;
}
