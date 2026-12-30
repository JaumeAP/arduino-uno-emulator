// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UnoParts.h"

#include <algorithm>
#include <cstring>

#include <sim_cycle_timers.h>

DEFINE_FIFO(avr_int_vector_p, avr_int_pending);

void endChip(avr_t *avr)
{
    Released released;
    avr_ioctl(avr, RELEASE, &released);
    avr_terminate(avr); // it still uses them

    // The IRQs that avr_terminate() leaves, with their names and listeners.
    // Those of the vectors are inside the parts, which are still here.
    avr_int_table_t &table = avr->interrupts;
    for (int i = 0; i < table.vector_count; i++) avr_free_irq(table.vector[i]->irq, AVR_INT_IRQ_COUNT);
    avr_free_irq(table.irq, AVR_INT_IRQ_COUNT);
    for (auto &io : avr->io)
        if (io.irq) avr_free_irq(io.irq, 9); // the 8 bits of a register, and all of them
    avr_free_irq(avr->irq, AVR_CORE_IRQ_COUNT);
    free(avr->irq_pool.irq);
    free(avr->data_names);
}

// Takes it out of the queue of 64 too. simavr would leave it there, where each
// new edge of a noise burst adds another one, until the burst pushes out
// interrupts that are still due.
static void unqueue(avr_t *avr, avr_int_vector_t *vector)
{
    avr_int_pending_t &queue = avr->interrupts.pending;
    for (int left = avr_int_pending_get_read_size(&queue); left > 0; left--)
    {
        avr_int_vector_t *queued = avr_int_pending_read(&queue);
        if (queued != vector) avr_int_pending_write(&queue, queued);
    }
}

void cancelInterrupt(avr_t *avr, avr_int_vector_t *vector)
{
    avr_regbit_clear(avr, vector->raised);
    avr_clear_interrupt(avr, vector);
    unqueue(avr, vector);
}

void ClockStop::handle(avr_io_t *io, const StopClock &request, std::initializer_list<avr_cycle_timer_t> timers)
{
    stopped = request.stopped;
    if (stopped)
    {
        for (avr_cycle_timer_t action : timers)
        {
            const avr_cycle_count_t status = avr_cycle_timer_status(io->avr, action, io);
            if (!status) continue;
            parked.push_back({action, status - 1});
            avr_cycle_timer_cancel(io->avr, action, io);
        }
        return;
    }
    for (const Parked &timer : parked)
        avr_cycle_timer_register(io->avr, std::max<avr_cycle_count_t>(timer.left, 1), timer.action, io);
    parked.clear();
}

void LastingInterrupt::attach(avr_t *chip, avr_int_vector_t *of)
{
    avr = chip;
    vector = of;
    // It stops being pending when its routine is called.
    const auto onPending = [](avr_irq_t *, uint32_t pending, void *param) {
        LastingInterrupt &interrupt = *(LastingInterrupt *)param;
        if (!pending && interrupt.flag()) avr_raise_interrupt(interrupt.avr, interrupt.vector);
    };
    avr_irq_register_notify(vector->irq + AVR_INT_IRQ_PENDING, onPending, this);
}

void LastingInterrupt::set(bool flag)
{
    if (flag) avr_raise_interrupt(avr, vector);
    else cancelInterrupt(avr, vector);
}

avr_ioport_t *portOf(avr_t *avr, char name)
{
    for (avr_io_t *part = avr->io_port; part; part = part->next)
        if (!strcmp(part->kind, "port") && ((avr_ioport_t *)part)->name == name) return (avr_ioport_t *)part;
    return nullptr;
}
