// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoEmulator.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include <sim_elf.h>
#include <sim_hex.h>

#include "HexFile.h"

// ATmega328P data space
static constexpr avr_io_addr_t TIFR0_ADDRESS = 0x35, TIFR2_ADDRESS = 0x37;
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

UnoEmulator::UnoEmulator(const std::string &hexFile)
{
    // simavr ends the whole program if it cannot read the file.
    if (hexFile.size() < 4 || hexFile.substr(hexFile.size() - 4) != ".hex" || !isWholeHex(hexFile))
        throw std::runtime_error("not a .hex file: " + hexFile);

    avr_global_logger_set(onlyErrors);
    elf_firmware_t firmware = {};
    strcpy(firmware.mmcu, "atmega328p");
    firmware.frequency = CPU_HZ;
    firmware.vcc = firmware.avcc = firmware.aref = 5000;
    sim_setup_firmware(hexFile.c_str(), 0, &firmware, "UnoEmulator");

    avr = avr_make_mcu_by_name("atmega328p");
    avr_init(avr);
    avr_load_firmware(avr, &firmware);
    pins.attach(avr);
    events.attach(avr);
    measurements.attach(avr);
    avr->run_cycle_limit = 1; // one instruction at a time
    avr->sleep = doNotWait;

    for (avr_io_addr_t flags = TIFR0_ADDRESS; flags <= TIFR2_ADDRESS; flags++)
        avr->io[AVR_DATA_TO_IO(flags)].w.c = onTimerFlagWrite;
    serial.attach(avr);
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
        measurements.watch();
        if (state == cpu_Done || state == cpu_Crashed || state == cpu_Stopped) return false;
    }
    return true;
}

void UnoEmulator::started()
{
    starts++;
    if (hung) memcpy(avr->flash + hungAt, replaced, 2);
    hung = false;
    measurements.restart();
    serial.restart();
    events.restart();
    pins.restart();
    if (startCallback) startCallback();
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

void UnoEmulator::write(uint16_t address, uint8_t value)
{
    avr_core_watch_write(avr, address, value);
}
