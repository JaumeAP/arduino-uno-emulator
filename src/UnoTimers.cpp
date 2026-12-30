// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <avr_ioport.h>
#include <avr_timer.h>

#include "Atmega328p.h"
#include "UnoParts.h"

using namespace m328p;

// ATmega328P data space
static constexpr avr_io_addr_t GTCCR = 0x43, ACSR = 0x50, TCCR1C = 0x82, ASSR = 0xB6;
static constexpr uint8_t PSRSYNC = 1 << 0, PSRASY = 1 << 1, TSM = 1 << 7; // of GTCCR
static constexpr uint8_t ACIC = 1 << 2, AS2 = 1 << 5, ICES1 = 1 << 6;

namespace
{

enum class Counting
{
    Normal,
    Compare,        // clear on compare match
    Fast,           // the PWM modes
    PhaseCorrect,   // up and down
    PhaseFrequency, // the same, but it takes the new compare values at the bottom
};
enum class Top
{
    Fixed,
    CompareA,
    Capture
};
struct Mode
{
    Counting counting;
    Top top;
    uint32_t fixed;
};

constexpr Mode MODES_8_BITS[8] = {
    {Counting::Normal, Top::Fixed, 0xFF},          {Counting::PhaseCorrect, Top::Fixed, 0xFF},
    {Counting::Compare, Top::CompareA, 0},         {Counting::Fast, Top::Fixed, 0xFF},
    {Counting::Normal, Top::Fixed, 0xFF},          {Counting::PhaseCorrect, Top::CompareA, 0},
    {Counting::Normal, Top::Fixed, 0xFF},          {Counting::Fast, Top::CompareA, 0},
};
constexpr Mode MODES_16_BITS[16] = {
    {Counting::Normal, Top::Fixed, 0xFFFF},        {Counting::PhaseCorrect, Top::Fixed, 0xFF},
    {Counting::PhaseCorrect, Top::Fixed, 0x1FF},   {Counting::PhaseCorrect, Top::Fixed, 0x3FF},
    {Counting::Compare, Top::CompareA, 0},         {Counting::Fast, Top::Fixed, 0xFF},
    {Counting::Fast, Top::Fixed, 0x1FF},           {Counting::Fast, Top::Fixed, 0x3FF},
    {Counting::PhaseFrequency, Top::Capture, 0},   {Counting::PhaseFrequency, Top::CompareA, 0},
    {Counting::PhaseCorrect, Top::Capture, 0},     {Counting::PhaseCorrect, Top::CompareA, 0},
    {Counting::Compare, Top::Capture, 0},          {Counting::Normal, Top::Fixed, 0xFFFF},
    {Counting::Fast, Top::Capture, 0},             {Counting::Fast, Top::CompareA, 0},
};

// What a compare match does to its pin: the COM bits.
enum Output
{
    DISCONNECTED,
    TOGGLE,
    CLEAR,
    SET
};

struct Timer
{
    avr_io_t io; // first, so that simavr's pointer to it is one to the timer
    avr_timer_t *regs;
    avr_ioport_t *port[2]; // of the output pins
    int number;
    uint32_t max; // 0xFF or 0xFFFF

    Mode mode;
    int modeNumber;
    uint32_t divider; // 0 with the clock off
    bool external, onRisingEdge;
    bool off, asleep; // by PRR, GTCCR or ASSR; and by a sleep mode

    // The clock has made `ticks` ticks, and the counter shows `count`. The
    // prescaler runs since the cycle `prescalerStart`.
    uint64_t ticks, edges;
    avr_cycle_count_t prescalerStart, asleepSince;
    uint32_t count;
    bool down;
    bool noMatch; // a write to the counter blocks the matches of the next tick
    uint8_t temp; // TEMP, the high byte that the 16-bit registers of Timer1 share
    uint32_t compare[2]; // in use: PWM modes take what is written later on
    bool level[2];

    avr_t *avr() const { return io.avr; }
    uint8_t &data(avr_io_addr_t address) const { return io.avr->data[address]; }
    uint32_t word(avr_io_addr_t low, avr_io_addr_t high) const { return data(low) | (high ? data(high) << 8 : 0); }
    uint32_t written(int channel) const { return word(regs->comp[channel].r_ocr, regs->comp[channel].r_ocrh); }

    bool twoSlopes() const { return mode.counting == Counting::PhaseCorrect || mode.counting == Counting::PhaseFrequency; }
    bool pwm() const { return twoSlopes() || mode.counting == Counting::Fast; }
    uint32_t top() const
    {
        if (mode.top == Top::CompareA) return compare[0];
        return mode.top == Top::Capture ? word(regs->r_icr, regs->r_icrh) : mode.fixed;
    }
    bool running() const { return divider && !off && !asleep; }
    uint64_t ticksNow() const { return external ? edges : (avr()->cycle - prescalerStart) / divider; }

    uint32_t ticksToEvent() const;
    void tickAtEvent();
    void sync();
    avr_cycle_count_t nextEvent() const;
    void stopClock(const StopClock &request);
    void schedule();
    void restartClock();

    Output output(int channel) const;
    void drive(int channel, bool newLevel);
    void matched(int channel, bool rising);
    void connectPins();
    void decode();
};

static avr_cycle_count_t onEvent(avr_t *, avr_cycle_count_t, void *param);

// From the count that the counter shows to the next one that does something:
// a compare value, the top or the bottom.
uint32_t Timer::ticksToEvent() const
{
    if (twoSlopes() && down)
    {
        uint32_t event = 0;
        for (uint32_t value : compare)
            if (value <= count) event = std::max(event, value);
        return count - event;
    }
    const uint32_t limit = top();
    uint32_t event = max;
    if (limit >= count) event = std::min(event, limit);
    for (uint32_t value : compare)
        if (value >= count) event = std::min(event, value);
    return event - count;
}

// The tick that leaves a count where something happens.
void Timer::tickAtEvent()
{
    const uint32_t from = count, limit = top();
    const bool matches = !noMatch;
    ticks++;
    noMatch = false;
    const bool hit[2] = {matches && from == compare[0], matches && from == compare[1]};
    bool overflow = false, atTop = false, wraps = false, turns = false, takesNew = false;

    if (!twoSlopes())
    {
        atTop = mode.counting != Counting::Normal && from == limit;
        wraps = atTop || from == max;
        overflow = mode.counting == Counting::Fast ? wraps : from == max;
        takesNew = wraps && mode.counting == Counting::Fast;
        count = wraps ? 0 : from + 1;
    }
    else if (!down)
    {
        // Above a top that has just come down it goes on to the end, and starts
        // again at the bottom.
        atTop = turns = down = from == limit;
        overflow = !turns && from == max;
        takesNew = (turns && mode.counting == Counting::PhaseCorrect) ||
                   (overflow && mode.counting == Counting::PhaseFrequency);
        count = overflow ? 0 : !turns ? from + 1 : from ? from - 1 : 0;
    }
    else if (from == 0)
    {
        down = false;
        overflow = true;
        takesNew = mode.counting == Counting::PhaseFrequency;
        count = limit ? 1 : 0;
    }
    else count = from - 1;

    if (takesNew)
        for (int channel = 0; channel < 2; channel++) compare[channel] = written(channel);

    // Everything is in place now: what follows can call back.
    const bool rising = !down;
    for (int channel = 0; channel < 2; channel++)
    {
        if (hit[channel])
        {
            // In fast PWM a compare value at the top leaves the pin as the bottom sets it.
            const bool ignored = mode.counting == Counting::Fast && compare[channel] >= limit &&
                                 (output(channel) == CLEAR || output(channel) == SET);
            if (!ignored) matched(channel, rising);
            avr_raise_interrupt(avr(), &regs->comp[channel].interrupt);
        }
        const Output what = output(channel);
        if (what != CLEAR && what != SET) continue;
        // The level a period starts with, and the one at the top, which is
        // that of the new compare value.
        if (wraps && mode.counting == Counting::Fast) drive(channel, what == CLEAR);
        if (turns) drive(channel, (compare[channel] >= limit) == (what == CLEAR));
    }
    if (overflow) avr_raise_interrupt(avr(), &regs->overflow);
    if (atTop && mode.top == Top::Capture) avr_raise_interrupt(avr(), &regs->icr);
}

// Brings the counter to the present.
void Timer::sync()
{
    if (!running()) return;
    for (uint64_t now; (now = ticksNow()) > ticks;)
    {
        const uint32_t before = ticksToEvent();
        const uint64_t left = now - ticks;
        const uint32_t step = (uint32_t)std::min<uint64_t>(before, left);
        ticks += step;
        if (step) noMatch = false;
        count = twoSlopes() && down ? count - step : count + step;
        if (left > before) tickAtEvent();
    }
}

avr_cycle_count_t Timer::nextEvent() const
{
    if (!running() || external) return 0;
    return prescalerStart + (ticks + ticksToEvent() + 1) * divider;
}

void Timer::schedule()
{
    const avr_cycle_count_t next = nextEvent();
    if (next) avr_cycle_timer_register(avr(), next - avr()->cycle, onEvent, this);
    else avr_cycle_timer_cancel(avr(), onEvent, this);
}

// The clock of a sleep mode, which stops the count where it is.
void Timer::stopClock(const StopClock &request)
{
    if (strcmp(request.kind, number == 2 ? TIMER2_KIND : TIMER_KIND) || request.stopped == asleep) return;
    if (request.stopped)
    {
        sync();
        asleepSince = avr()->cycle;
    }
    else prescalerStart += avr()->cycle - asleepSince;
    asleep = request.stopped;
    schedule();
}

// The count stays, whatever the clock did before.
void Timer::restartClock()
{
    if (divider) ticks = ticksNow();
}

avr_cycle_count_t onEvent(avr_t *, avr_cycle_count_t, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    return timer.nextEvent();
}

// -------------------------
// OUTPUT PINS
// -------------------------

Output Timer::output(int channel) const
{
    const Output what = (Output)avr_regbit_get(avr(), regs->comp[channel].com);
    if (what != TOGGLE || !pwm()) return what;
    // Only channel A can toggle in a PWM mode, and only in some of them.
    const bool can = mode.top == Top::CompareA || (number == 1 && modeNumber == 14);
    return channel == 0 && can ? TOGGLE : DISCONNECTED;
}

void Timer::drive(int channel, bool newLevel)
{
    if (level[channel] == newLevel) return;
    level[channel] = newLevel;
    connectPins();
    avr_raise_irq(io.irq + TIMER_IRQ_OUT_COMP + channel, newLevel);
}

void Timer::matched(int channel, bool rising)
{
    const Output what = output(channel);
    if (what == TOGGLE) drive(channel, !level[channel]);
    else if (what != DISCONNECTED) drive(channel, (what == SET) == (rising || !twoSlopes()));
}

void Timer::connectPins()
{
    for (int channel = 0; channel < 2; channel++)
        avr_ioport_override(port[channel], 0, regs->comp[channel].com_pin.bit, output(channel) != DISCONNECTED,
                            level[channel]);
}

// -------------------------
// REGISTERS
// -------------------------

void Timer::decode()
{
    modeNumber = avr_regbit_get_array(avr(), regs->wgm, ARRAY_SIZE(regs->wgm));
    mode = number == 1 ? MODES_16_BITS[modeNumber] : MODES_8_BITS[modeNumber];
    if (!pwm())
        for (int channel = 0; channel < 2; channel++) compare[channel] = written(channel);
    if (!twoSlopes()) down = false;

    const int clock = avr_regbit_get_array(avr(), regs->cs, ARRAY_SIZE(regs->cs));
    external = clock && regs->cs_div[clock] == AVR_TIMER_EXTCLK_CHOOSE;
    onRisingEdge = clock & 1;
    divider = !clock ? 0 : external ? 1 : 1u << regs->cs_div[clock];

    static constexpr uint8_t POWER_OFF[3] = {PRTIM0, PRTIM1, PRTIM2};
    const uint8_t held = number == 2 ? PSRASY : PSRSYNC;
    // Timer2 has no 32 kHz crystal on the UNO: its pins are those of the 16 MHz one.
    off = (data(PRR) & POWER_OFF[number]) || ((data(GTCCR) & TSM) && (data(GTCCR) & held)) ||
          (number == 2 && (data(ASSR) & AS2));
}

static void onControl(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    // The bits that force a match are always read as 0.
    const bool forces = address == (timer.number == 1 ? TCCR1C : timer.regs->cs[0].reg);
    avr_core_watch_write(avr, address, forces ? value & 0x3F : value);
    timer.decode();
    timer.restartClock();
    if (forces && !timer.pwm())
        for (int channel = 0; channel < 2; channel++)
            if (value & (0x80 >> channel)) timer.matched(channel, true);
    timer.connectPins();
    timer.schedule();
}

static uint8_t onCountRead(avr_t *avr, avr_io_addr_t address, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    timer.data(timer.regs->r_tcnt) = timer.count;
    // Reading the low byte takes the high one to TEMP, at the same time.
    if (timer.regs->r_tcnth) timer.data(timer.regs->r_tcnth) = timer.temp = timer.count >> 8;
    return avr_core_watch_read(avr, address);
}

// The high byte of a register of 16 bits is written first, and only as far as
// TEMP. The low byte takes it with it.
static void onHighWrite(avr_t *, avr_io_addr_t, uint8_t value, void *param) { ((Timer *)param)->temp = value; }

static uint8_t onHighRead(avr_t *, avr_io_addr_t, void *param) { return ((Timer *)param)->temp; }

static uint8_t onCaptureRead(avr_t *avr, avr_io_addr_t address, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.temp = timer.data(timer.regs->r_icrh);
    return avr_core_watch_read(avr, address);
}

static void onCountWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    avr_core_watch_write(avr, address, value);
    if (timer.regs->r_tcnth) timer.data(timer.regs->r_tcnth) = timer.temp;
    timer.count = timer.word(timer.regs->r_tcnt, timer.regs->r_tcnth);
    timer.noMatch = true;
    timer.schedule();
}

static void onCompareWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    avr_core_watch_write(avr, address, value);
    for (int channel = 0; channel < 2; channel++)
        if (address == timer.regs->comp[channel].r_ocr && timer.regs->comp[channel].r_ocrh)
            timer.data(timer.regs->comp[channel].r_ocrh) = timer.temp;
    if (!timer.pwm())
        for (int channel = 0; channel < 2; channel++) timer.compare[channel] = timer.written(channel);
    timer.schedule();
}

static void onCaptureWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    // It is written only in the modes where it is the top.
    if (timer.mode.top != Top::Capture) return;
    timer.sync();
    avr_core_watch_write(avr, address, value);
    timer.data(timer.regs->r_icrh) = timer.temp;
    timer.schedule();
}

// Clears flags.
static void onFlagsWrite(avr_t *avr, avr_io_addr_t, uint8_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    timer.sync();
    avr_int_vector_t *const vectors[] = {&timer.regs->overflow, &timer.regs->icr, &timer.regs->comp[0].interrupt,
                                         &timer.regs->comp[1].interrupt};
    for (avr_int_vector_t *vector : vectors)
        if (vector->vector && ((value >> vector->raised.bit) & 1)) cancelInterrupt(avr, vector);
}

static int onFlagBit(avr_t *avr, uint8_t bit, uint8_t value, void *param)
{
    if (value) onFlagsWrite(avr, 0, 1 << bit, param);
    return 1;
}

static void onMaskWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *param)
{
    ((Timer *)param)->sync(); // the flags, as they are when it is written
    avr_core_watch_write(avr, address, value);
}

static void onReset(avr_io_t *io);

template <typename Action> static void eachTimer(avr_t *avr, Action action)
{
    for (avr_io_t *part = avr->io_port; part; part = part->next)
        if (part->reset == onReset) action(*(Timer *)part);
}

// PRR and GTCCR, which are of all of them.
static void onSharedWrite(avr_t *avr, avr_io_addr_t address, uint8_t value, void *)
{
    eachTimer(avr, [](Timer &timer) { timer.sync(); });
    avr_core_watch_write(avr, address, value);
    eachTimer(avr, [&](Timer &timer) {
        if (address == GTCCR && (value & (timer.number == 2 ? PSRASY : PSRSYNC))) timer.prescalerStart = avr->cycle;
        timer.decode();
        timer.restartClock();
        timer.schedule();
    });
    // The bits that restart the prescalers go back to 0 unless TSM holds them.
    if (address == GTCCR && !(value & TSM)) avr->data[GTCCR] = 0;
}

// -------------------------
// INPUT PINS
// -------------------------

static void onClockPin(avr_irq_t *irq, uint32_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    if (!timer.external || !timer.running() || !irq->value == !value || timer.onRisingEdge != (bool)value) return;
    timer.edges++;
    timer.sync();
}

static void onCapture(avr_irq_t *irq, uint32_t value, void *param)
{
    Timer &timer = *(Timer *)param;
    const bool rising = timer.data(timer.regs->ices.reg) & ICES1;
    if (timer.off || timer.asleep || timer.mode.top == Top::Capture || !irq->value == !value || rising != (bool)value)
        return;
    timer.sync();
    timer.data(timer.regs->r_icr) = timer.count;
    timer.data(timer.regs->r_icrh) = timer.count >> 8;
    avr_raise_interrupt(timer.avr(), &timer.regs->icr);
}

static void onCapturePin(avr_irq_t *irq, uint32_t value, void *param)
{
    // The analog comparator can take its place.
    if (!(((Timer *)param)->data(ACSR) & ACIC)) onCapture(irq, value, param);
}

// -------------------------
// THE PART OF THE CHIP
// -------------------------

static void onReset(avr_io_t *io)
{
    Timer &timer = *(Timer *)io;
    avr_cycle_timer_cancel(io->avr, onEvent, &timer);
    timer.ticks = timer.edges = 0;
    timer.prescalerStart = 0;
    timer.count = 0;
    timer.temp = 0;
    timer.noMatch = timer.down = timer.asleep = timer.level[0] = timer.level[1] = false;
    timer.compare[0] = timer.compare[1] = 0;
    timer.decode();
    for (avr_io_t *part = io->avr->io_port; part; part = part->next)
        for (int channel = 0; channel < 2; channel++)
            if (!strcmp(part->kind, "port") && ((avr_ioport_t *)part)->r_port == timer.regs->comp[channel].com_pin.reg)
                timer.port[channel] = (avr_ioport_t *)part;

    const auto listen = [&](avr_regbit_t pin, avr_irq_notify_t callback) {
        avr_ioport_getirq_t request = {};
        request.bit = pin;
        if (pin.reg && avr_ioctl(io->avr, AVR_IOCTL_IOPORT_GETIRQ_REGBIT, &request) > 0)
            avr_irq_register_notify(request.irq[0], callback, &timer);
    };
    if (timer.number != 2) listen(timer.regs->ext_clock_pin, onClockPin);
    listen(timer.regs->icp, onCapturePin);
    avr_irq_register_notify(io->irq + TIMER_IRQ_IN_ICP, onCapture, &timer);
}

} // namespace

static const char *const IRQ_NAMES[TIMER_IRQ_COUNT] = {"8>pwm0", "8>pwm1", "8>pwm2", "<icp", ">compa", ">compb", ">compc"};

extern "C" void avr_timer_init(avr_t *avr, avr_timer_t *regs)
{
    Timer *timer = makePart<Timer>(avr, TIMER_KIND, IRQ_NAMES, AVR_IOCTL_TIMER_GETIRQ(regs->name), TIMER_IRQ_COUNT, onReset);
    timer->regs = regs;
    timer->number = regs->name - '0';
    timer->max = regs->r_tcnth ? 0xFFFF : 0xFF;
    avr_register_vector(avr, &regs->overflow);
    avr_register_vector(avr, &regs->icr);

    avr_register_io_write(avr, regs->wgm[0].reg, onControl, timer);
    avr_register_io_write(avr, regs->cs[0].reg, onControl, timer);
    if (timer->number == 1) avr_register_io_write(avr, TCCR1C, onControl, timer);
    if (timer->number == 2) avr_register_io_write(avr, ASSR, onControl, timer);
    if (timer->number == 0)
    {
        avr_register_io_write(avr, PRR, onSharedWrite, nullptr);
        avr_register_io_write(avr, GTCCR, onSharedWrite, nullptr);
    }
    avr_register_io_read(avr, regs->r_tcnt, onCountRead, timer);
    avr_register_io_write(avr, regs->r_tcnt, onCountWrite, timer);
    if (regs->r_icr) avr_register_io_write(avr, regs->r_icr, onCaptureWrite, timer);
    for (int channel = 0; channel < 2; channel++)
    {
        avr_register_vector(avr, &regs->comp[channel].interrupt);
        avr_register_io_write(avr, regs->comp[channel].r_ocr, onCompareWrite, timer);
        if (regs->comp[channel].r_ocrh)
            avr_register_io_write(avr, regs->comp[channel].r_ocrh, onHighWrite, timer);
    }
    if (timer->max == 0xFFFF)
    {
        avr_register_io_write(avr, regs->r_tcnth, onHighWrite, timer);
        avr_register_io_write(avr, regs->r_icrh, onHighWrite, timer);
        avr_register_io_read(avr, regs->r_tcnth, onHighRead, timer);
        avr_register_io_read(avr, regs->r_icr, onCaptureRead, timer);
        avr_register_io_read(avr, regs->r_icrh, onHighRead, timer);
    }
    avr_register_io_write(avr, regs->overflow.raised.reg, onFlagsWrite, timer);
    avr_register_io_bit_write(avr, regs->overflow.raised.reg, onFlagBit, timer);
    avr_register_io_write(avr, regs->overflow.enable.reg, onMaskWrite, timer);
}
