// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoSleep.h"

#include <algorithm>

#include <sim_io.h>

#include "UnoTimers.h"

// ATmega328P data space
static constexpr avr_io_addr_t SMCR = 0x53, WDTCSR = 0x60, ADCSRA = 0x7A;
static constexpr uint8_t SE = 1 << 0, WDE = 1 << 3, ADIF = 1 << 4, ADSC = 1 << 6, ADEN = 1 << 7;

enum SleepMode
{
    IDLE = 0,
    ADC_NOISE_REDUCTION = 1,
    POWER_DOWN = 2,
    POWER_SAVE = 3,
    STANDBY = 6,
    EXTENDED_STANDBY = 7
};
// The crystal has to start again, which takes as long as the fuses of the UNO
// say, unless a standby has kept it running.
static constexpr avr_cycle_count_t CRYSTAL_START = 16384, STANDBY_START = 6, SLEEP_RESPONSE = 4;

void passTime(avr_t *avr, avr_cycle_count_t limit)
{
    const avr_cycle_timer_slot_t *next = avr->cycle_timers.timer;
    if (next) limit = std::min(limit, next->when);
    avr->cycle = std::max(limit, avr->cycle + 1);
    avr_cycle_timer_process(avr);
}

void UnoSleep::restart()
{
    asleep = stopped = waking = false;
}

bool UnoSleep::pass(avr_cycle_count_t limit)
{
    if (!asleep)
    {
        if (!(avr->data[SMCR] & SE))
        {
            avr->state = cpu_Running; // the instruction does nothing
            return true;
        }
        if (!avr->sreg[S_I] && !(avr->data[WDTCSR] & WDE)) return false;
        fallAsleep();
    }

    // Already woken from outside, between two runs: no time goes by first.
    if (waking || avr->state != cpu_Running) passTime(avr, waking ? std::min(limit, awakeAt) : limit);
    // With the interrupts off, one that comes does not wake the chip.
    if (avr->state == cpu_Running && !waking && !avr->sreg[S_I]) avr->state = cpu_Sleeping;
    if (avr->state == cpu_Running && !waking)
    {
        const bool noCrystal = mode == POWER_DOWN || mode == POWER_SAVE;
        const bool standby = mode == STANDBY || mode == EXTENDED_STANDBY;
        waking = true;
        awakeAt = avr->cycle + (noCrystal ? CRYSTAL_START : standby ? STANDBY_START : 0);
    }
    if (!waking) return true;
    avr->state = cpu_Sleeping;
    if (avr->cycle >= awakeAt) wakeUp();
    return true;
}

void UnoSleep::fallAsleep()
{
    asleep = true;
    mode = (avr->data[SMCR] >> 1) & 7;
    if (mode == IDLE) return;

    stopped = true;
    // Timer2 goes on, to wake the chip, in power-save and extended standby.
    stopTimers(avr, mode == POWER_SAVE || mode == EXTENDED_STANDBY);
    const bool adcRuns = mode == ADC_NOISE_REDUCTION;
    for (UnoClocks::Part part : {UnoClocks::UART, UnoClocks::SPI, UnoClocks::TWI, UnoClocks::COMPARATOR})
        clocks.stopAsleep(part);
    if (!adcRuns)
    {
        clocks.stopAsleep(UnoClocks::ADC);
        clocks.stopAsleep(UnoClocks::EEPROM); // it cannot wake the chip from here
    }

    // This mode is there to convert in silence: it starts a conversion.
    const uint8_t adc = avr->data[ADCSRA];
    if (adcRuns && (adc & ADEN) && !(adc & ADSC))
    {
        const auto &write = avr->io[AVR_DATA_TO_IO(ADCSRA)].w;
        write.c(avr, ADCSRA, (adc | ADSC) & ~ADIF, write.param);
    }
}

void UnoSleep::wakeUp()
{
    if (stopped)
    {
        resumeTimers(avr);
        clocks.wakeUp();
    }
    restart();
    avr->state = cpu_Running;
    // The interrupt comes before the next instruction, also when SEI was just
    // before SLEEP, and later than with the chip awake.
    avr->cycle += SLEEP_RESPONSE;
    while (avr->interrupt_state < 0) avr_service_interrupts(avr);
    if (avr->interrupt_state) avr_service_interrupts(avr);
}
