// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEmulator.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>

#include <avr_adc.h>
#include <avr_eeprom.h>

#include "Atmega328p.h"
#include "HexFile.h"
#include "SimavrStep.h"
#include "UnoParts.h"

using namespace m328p;

// What the fuses of the UNO choose: how long a reset lasts, and the place of
// the bootloader.
static constexpr double RESET_SECONDS = 0.065;
static constexpr uint8_t LOW_FUSE = 0xFF, HIGH_FUSE = 0xDE, EXTENDED_FUSE = 0xFD;
static constexpr uint32_t BOOTLOADER_START = 0x7E00, FLASH_END = 0x8000;

static void onlyErrors(avr_t *, const int level, const char *format, va_list arguments)
{
    if (level == LOG_ERROR) vfprintf(stderr, format, arguments);
}

// simavr would wait in real time.
static void doNotWait(avr_t *, avr_cycle_count_t) {}

// Puts in the flash the bytes that readHex accepted.
static void program(avr_t *avr, const std::map<uint32_t, uint8_t> &code)
{
    for (const auto &[address, byte] : code) avr->flash[address] = byte;
}

UnoEmulator::UnoEmulator(const std::string &hexFile)
{
    const bool named = hexFile.size() >= 4 && hexFile.substr(hexFile.size() - 4) == ".hex";
    const std::map<uint32_t, uint8_t> code = named ? readHex(hexFile) : std::map<uint32_t, uint8_t>();
    if (code.empty()) throw std::runtime_error("not a .hex file: " + hexFile);
    if (code.rbegin()->first >= FLASH_END) throw std::runtime_error("too big for the flash: " + hexFile);

    avr_global_logger_set(onlyErrors);
    avr = avr_make_mcu_by_name("atmega328p");
    avr_init(avr);
    avr->frequency = CPU_HZ;
    avr->vcc = avr->avcc = avr->aref = 5000; // mV
    program(avr, code);
    avr->fuse[0] = LOW_FUSE;
    avr->fuse[1] = HIGH_FUSE;
    avr->fuse[2] = EXTENDED_FUSE;
    pins.attach(avr);
    events.attach(avr);
    measurements.attach(avr);
    measurements.fillRam();
    clocks.attach(avr);
    triggers.attach(avr);
    interrupts.attach(avr);
    buses.attach(avr);
    sleep.attach(avr);
    avr->run_cycle_limit = 1; // one instruction at a time
    avr->sleep = doNotWait;
    serial.attach(avr);
    registers.attach(avr); // the last one: it wraps what the others registered
    setTemperature(25);
}

UnoEmulator::~UnoEmulator()
{
    endChip(avr);
    free(avr);
}

// -------------------------
// RUNNING
// -------------------------

bool UnoEmulator::runUntil(double end)
{
    while (seconds() < end)
    {
        if (resetting.due()) resetNow();
        const avr_cycle_count_t last = (avr_cycle_count_t)std::ceil(clock.cycles(end));
        if (resetting.holds(avr->cycle))
        {
            passTime(avr, resetting.heldUntil(last));
            continue;
        }
        if (resetting.starting(avr->pc == avr->reset_pc)) started();

        if (avr->state == cpu_Sleeping || sleep.sleeping())
        {
            const UnoSleep::Slept slept = sleep.pass(last);
            if (slept == UnoSleep::FOR_EVER)
            {
                avr->state = cpu_Done;
                return false;
            }
            if (slept == UnoSleep::ASLEEP) continue;
        }
        const Step ran = step(avr);
        if (ran.kind == Step::STOPPED) return false;
        if (ran.kind == Step::RESET) afterReset(ran.cycle, ran.mcusr | UnoReset::WATCHDOG);
        measurements.watch();
    }
    return true;
}

void UnoEmulator::started()
{
    if (hung) memcpy(avr->flash + hungAt, replaced, 2);
    hung = false;
    measurements.restart();
    if (startCallback) startCallback();
}

// -------------------------
// RESETS
// -------------------------

void UnoEmulator::resetNow()
{
    const avr_cycle_count_t cycle = avr->cycle;
    const UnoReset::Cause cause = resetting.take(avr->data[MCUSR]);
    if (cause.ramLost) measurements.fillRam();
    avr_reset(avr);
    afterReset(cycle, cause.mcusr);
}

// simavr has just reset the chip, and everything in it counts from cycle 0.
void UnoEmulator::afterReset(avr_cycle_count_t cycle, uint8_t causes)
{
    avr->cycle = cycle;
    const auto startsAt = (avr_cycle_count_t)std::ceil(clock.cycles(clock.seconds(cycle) + RESET_SECONDS));
    resetting.done(startsAt);
    for (avr_cycle_timer_slot_t *slot = avr->cycle_timers.timer; slot; slot = slot->next)
        slot->when = slot->when - cycle + startsAt; // those of the reset count from there
    avr->data[MCUSR] = causes;
    clocks.restart();
    interrupts.restart();
    triggers.restart();
    sleep.restart();
    events.reschedule();
    pins.restart();
    serial.restart();
    buses.restart();
}

// -------------------------
// THE BOARD
// -------------------------

void UnoEmulator::reset() { resetting.press(); }

void UnoEmulator::setAnalog(int input, double volts)
{
    if (input < 0 || input > 5) throw std::out_of_range("the UNO has analog inputs 0 to 5");
    pins.setVoltage(A0 + input, volts);
}

void UnoEmulator::setSupply(double volts)
{
    avr->vcc = avr->avcc = avr->aref = (uint32_t)lround(std::max(0.0, volts) * 1000);
    pins.setSupply(std::max(0.0, volts));
    resetting.setSupply(volts);
}

std::vector<uint8_t> UnoEmulator::eeprom() const
{
    std::vector<uint8_t> bytes(1024);
    avr_eeprom_desc_t request = {bytes.data(), 0, (uint32_t)bytes.size()};
    avr_ioctl(avr, AVR_IOCTL_EEPROM_GET, &request);
    return bytes;
}

void UnoEmulator::setEeprom(const std::vector<uint8_t> &bytes)
{
    if (bytes.empty()) return;
    std::vector<uint8_t> copy(bytes.begin(), bytes.begin() + std::min<size_t>(bytes.size(), 1024));
    avr_eeprom_desc_t request = {copy.data(), 0, (uint32_t)copy.size()};
    avr_ioctl(avr, AVR_IOCTL_EEPROM_SET, &request);
}

void UnoEmulator::setTemperature(double celsius)
{
    // The three typical voltages of the datasheet: 242 mV at -45 C, 314 mV at
    // 25 C and 380 mV at 85 C.
    const double slope = celsius < 25 ? (314.0 - 242.0) / 70 : (380.0 - 314.0) / 60;
    avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_TEMP),
                  (uint32_t)lround(std::max(0.0, 314 + (celsius - 25) * slope)));
}

void UnoEmulator::setClockError(double ppm)
{
    clock.setRate(avr->cycle, CPU_HZ * (1 + ppm / 1e6));
    // For what has its own clock: the watchdog and the EEPROM.
    avr->frequency = (uint32_t)lround(clock.rate());
    events.reschedule();
}

void UnoEmulator::loadBootloader(const std::string &hexFile)
{
    const std::map<uint32_t, uint8_t> code = readHex(hexFile);
    if (code.empty() || code.begin()->first != BOOTLOADER_START || code.rbegin()->first >= FLASH_END)
        throw std::runtime_error("not a bootloader of the UNO: " + hexFile);
    program(avr, code);
    avr->reset_pc = BOOTLOADER_START;
    if (!resetting.starts()) avr->pc = BOOTLOADER_START;
}

// -------------------------
// FAULTS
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

uint8_t UnoEmulator::read(uint16_t address) const
{
    if (address > RAM_END) throw std::out_of_range("the data space ends at 0x8FF");
    return avr->data[address];
}

void UnoEmulator::write(uint16_t address, uint8_t value)
{
    if (address > RAM_END) throw std::out_of_range("the data space ends at 0x8FF");
    avr_core_watch_write(avr, address, value);
}
