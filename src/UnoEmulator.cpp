// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEmulator.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include <avr_adc.h>
#include <avr_eeprom.h>
#include <sim_elf.h>
#include <sim_hex.h>

#include "HexFile.h"
#include "UnoParts.h"

// ATmega328P data space
static constexpr avr_io_addr_t SMCR_ADDRESS = 0x53, MCUSR_ADDRESS = 0x54, WDTCSR_ADDRESS = 0x60;
static constexpr uint8_t SE = 1 << 0, WDE = 1 << 3;

// What the fuses of the UNO choose: how long a reset lasts, the voltage below
// which the chip stops, and the place of the bootloader.
static constexpr double RESET_SECONDS = 0.065, BROWN_OUT_VOLTS = 2.7, BROWN_OUT_HYSTERESIS = 0.05;
static constexpr uint8_t LOW_FUSE = 0xFF, HIGH_FUSE = 0xDE, EXTENDED_FUSE = 0xFD;
static constexpr uint32_t BOOTLOADER_START = 0x7E00, FLASH_END = 0x8000;
static constexpr uint16_t LAST_ADDRESS = 0x8FF; // of the data space
// The RAM forgets, and the next start is a power-on.
static constexpr double POWER_ON_VOLTS = 1.1;

static void onlyErrors(avr_t *, const int level, const char *format, va_list arguments)
{
    if (level == LOG_ERROR) vfprintf(stderr, format, arguments);
}

// simavr would wait in real time.
static void doNotWait(avr_t *, avr_cycle_count_t) {}

UnoEmulator::UnoEmulator(const std::string &hexFile)
{
    // simavr ends the whole program if it cannot read the file, or if what is in
    // it does not fit.
    const bool named = hexFile.size() >= 4 && hexFile.substr(hexFile.size() - 4) == ".hex";
    const std::map<uint32_t, uint8_t> code = named ? readHex(hexFile) : std::map<uint32_t, uint8_t>();
    if (code.empty()) throw std::runtime_error("not a .hex file: " + hexFile);
    if (code.rbegin()->first >= FLASH_END) throw std::runtime_error("too big for the flash: " + hexFile);

    avr_global_logger_set(onlyErrors);
    elf_firmware_t firmware = {};
    strcpy(firmware.mmcu, "atmega328p");
    firmware.frequency = CPU_HZ;
    firmware.vcc = firmware.avcc = firmware.aref = 5000;
    sim_setup_firmware(hexFile.c_str(), 0, &firmware, "UnoEmulator");

    avr = avr_make_mcu_by_name("atmega328p");
    avr_init(avr);
    avr_load_firmware(avr, &firmware);
    // simavr stops at an empty line: all that readHex accepted goes in.
    for (const auto &[address, byte] : code) avr->flash[address] = byte;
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
        if (resetDue) resetNow();
        const avr_cycle_count_t last = (avr_cycle_count_t)std::ceil(clock.cycles(end));
        if (noSupply || avr->cycle < startsAt)
        {
            passTime(avr, noSupply ? last : std::min(last, startsAt));
            continue;
        }
        if (avr->pc == avr->reset_pc && !atStart) started();
        atStart = avr->pc == avr->reset_pc;

        // The watchdog resets the chip by taking the place of avr->run.
        const avr_run_t run = avr->run;
        if (avr->state == cpu_Sleeping || sleep.sleeping())
        {
            const bool canWake = sleep.pass(last);
            if (!canWake)
            {
                avr->state = cpu_Done;
                return false;
            }
            if (avr->run == run) continue;
        }
        if (!runInstruction()) return false;
        measurements.watch();
    }
    return true;
}

bool UnoEmulator::runInstruction()
{
    const avr_cycle_count_t before = avr->cycle;
    const uint8_t causes = avr->data[MCUSR_ADDRESS];
    int state = avr_run(avr);
    // simavr sets its clock back to zero in a restart.
    if (avr->cycle < before)
    {
        afterReset(before, causes | WATCHDOG_RESET);
        return true;
    }
    // It takes a sleep with the interrupts off for the end, but SLEEP does
    // nothing unless SMCR allows it, and the watchdog can still reset the chip.
    if (state == cpu_Done && (!(avr->data[SMCR_ADDRESS] & SE) || (avr->data[WDTCSR_ADDRESS] & WDE)))
        state = avr->state = cpu_Sleeping;
    // simavr has already slept a while: that is for UnoSleep to do.
    if (state == cpu_Sleeping) avr->cycle = before + 1;
    return state != cpu_Done && state != cpu_Crashed && state != cpu_Stopped;
}

void UnoEmulator::started()
{
    starts++;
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
    const uint8_t causes = ramLost ? POWER_ON : avr->data[MCUSR_ADDRESS] | resetCauses;
    resetCauses = 0;
    resetDue = false;
    if (ramLost) measurements.fillRam();
    ramLost = false;
    avr_reset(avr);
    afterReset(cycle, causes);
}

// simavr has just reset the chip, and everything in it counts from cycle 0.
void UnoEmulator::afterReset(avr_cycle_count_t cycle, uint8_t causes)
{
    avr->cycle = cycle;
    startsAt = (avr_cycle_count_t)std::ceil(clock.cycles(clock.seconds(cycle) + RESET_SECONDS));
    for (avr_cycle_timer_slot_t *slot = avr->cycle_timers.timer; slot; slot = slot->next)
        slot->when = slot->when - cycle + startsAt; // those of the reset count from there
    avr->data[MCUSR_ADDRESS] = causes;
    atStart = false;
    clocks.restart();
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

void UnoEmulator::reset()
{
    resetCauses |= EXTERNAL_RESET;
    resetDue = true;
}

void UnoEmulator::setAnalog(int input, double volts)
{
    if (input < 0 || input > 5) throw std::out_of_range("the UNO has analog inputs 0 to 5");
    pins.setVoltage(A0 + input, volts);
}

void UnoEmulator::setSupply(double volts)
{
    avr->vcc = avr->avcc = avr->aref = (uint32_t)lround(std::max(0.0, volts) * 1000);
    pins.setSupply(std::max(0.0, volts));
    if (volts < POWER_ON_VOLTS) ramLost = true;
    const bool wasOff = noSupply;
    noSupply = volts < BROWN_OUT_VOLTS + (wasOff ? BROWN_OUT_HYSTERESIS : 0);
    // Reset when it goes, to let the pins go, and when it is back, for the time
    // that a reset lasts.
    if (noSupply && !wasOff) resetCauses |= BROWN_OUT;
    if (noSupply != wasOff) resetDue = true;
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
    for (const auto &[address, byte] : code) avr->flash[address] = byte;
    avr->reset_pc = BOOTLOADER_START;
    if (!starts) avr->pc = BOOTLOADER_START;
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
    if (address > LAST_ADDRESS) throw std::out_of_range("the data space ends at 0x8FF");
    return avr->data[address];
}

void UnoEmulator::write(uint16_t address, uint8_t value)
{
    if (address > LAST_ADDRESS) throw std::out_of_range("the data space ends at 0x8FF");
    avr_core_watch_write(avr, address, value);
}
