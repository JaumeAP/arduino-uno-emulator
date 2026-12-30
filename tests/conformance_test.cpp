// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   conformance_test <the .hex of tests/conformance>
//
// What the emulator does, against what a real UNO does (docs/fidelity-audit.md).
// A difference already known does not fail the test; it fails when a known one
// starts to match, so that the mark is taken away.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "UnoEmulator.h"

struct Expected
{
    const char *name;
    double low, high;
    bool known; // the emulator is known to differ
};

static const Expected EXPECTED[] = {
    {"reset_cause_at_power_on", 1, 1, false},
    {"reset_cause_after_watchdog", 8, 8, false},
    {"eeprom_after_watchdog", 77, 77, false},
    {"watchdog_250ms_ms", 305, 345, false}, // and the 65 ms of the reset
    {"cycles_10_nop", 10, 10, false},
    {"cycles_rcall_ret", 9, 9, false},
    {"cycles_mul", 3, 3, false},
    {"cycles_lds_sts", 4, 4, false},
    {"cycles_push_pop", 4, 4, false},
    {"cycles_lpm", 3, 3, false},
    {"timer_stopped_keeps_count", 1000, 1010, false},
    {"timer_ctc_flags", 2, 2, false}, // OCF1A without TOV1
    {"timer_compare_buffered", 0, 0, false},
    {"timer2_phase_correct_half_us", 4078, 4082, false},
    {"toggle_by_pin_register", 1, 1, false},
    {"adc_1v_avcc", 203, 207, false},
    {"adc_0v55_internal", 508, 516, false},
    {"adc_bandgap", 223, 227, false},
    {"adc_ground", 0, 1, false},
    {"adc_temperature", 260, 400, false}, // 314 mV at 25 C
    {"adc_100_reads_us", 10400, 12000, false},
    {"eeprom_10_writes_us", 30000, 40000, false},
    {"uart_200_bytes_9600_us", 204000, 212000, false},
    {"twi_nobody_answers", 2, 2, false},
    {"pin_change_interrupts", 1, 1, false},
    {"input_capture_flag", 1, 1, false},
    {"millis_with_timer0_off", 0, 1, false},
    {"power_down_woken_by_watchdog", 1, 1, false},
    {"sleep_without_enable_us", 0, 20, false},
    {"on_pin_repeated_calls", 0, 0, false},
    // PWM of analogWrite(pin, 64): the rate, and the share of the time high as
    // onPin() tells it and as pin() reads it.
    {"pwm_3_hz", 475, 505, false},
    {"pwm_3_duty", 23, 27, false},
    {"pwm_3_read", 23, 27, false},
    {"pwm_5_hz", 950, 1005, false},
    {"pwm_5_duty", 23, 27, false},
    {"pwm_5_read", 23, 27, false},
    {"pwm_6_hz", 950, 1005, false},
    {"pwm_6_duty", 23, 27, false},
    {"pwm_6_read", 23, 27, false},
    {"pwm_9_hz", 475, 505, false},
    {"pwm_9_duty", 23, 27, false},
    {"pwm_9_read", 23, 27, false},
    {"pwm_10_hz", 475, 505, false},
    {"pwm_10_duty", 23, 27, false},
    {"pwm_10_read", 23, 27, false},
    {"pwm_11_hz", 475, 505, false},
    {"pwm_11_duty", 23, 27, false},
    {"pwm_11_read", 23, 27, false},
};

struct Wave
{
    int pin, level = -1, rises = 0, samples = 0, sampledHigh = 0;
    double firstRise = 0, lastRise = 0, rose = 0, high = 0, highAtRise = 0;
};

int main(int argc, char **argv)
{
    if (argc != 2) return 2;

    UnoEmulator board(argv[1]);
    std::map<std::string, double> seen;
    std::vector<Wave> waves = {{3}, {5}, {6}, {9}, {10}, {11}};
    bool measuring = false, done = false;
    int repeated = 0;
    double hung = 0;

    for (Wave &wave : waves)
        board.onPin(wave.pin, [&](bool high) {
            const double now = board.seconds();
            if (measuring && wave.level == (int)high) repeated++;
            if (wave.level == (int)high) return;
            wave.level = high;
            if (!measuring) return;
            if (high)
            {
                if (!wave.rises++) wave.firstRise = now;
                wave.lastRise = wave.rose = now;
                wave.highAtRise = wave.high;
            }
            else if (wave.rises)
                wave.high += now - wave.rose;
        });

    const UnoEmulator::Event sample = [&](double now) {
        if (!measuring) return -1.0;
        for (Wave &wave : waves)
        {
            wave.samples++;
            wave.sampledHigh += board.pin(wave.pin);
        }
        return now + 0.000037; // not a divisor of the periods
    };

    board.setPin(8, false);
    board.setAnalog(0, 1.0);
    board.setAnalog(1, 0.55);

    std::string line;
    board.onSerial([&](uint8_t byte) {
        if (byte == '\r') return;
        if (byte != '\n')
        {
            line += (char)byte;
            return;
        }
        const size_t space = line.find(' ');
        if (space != std::string::npos) seen[line.substr(0, space)] = atof(line.c_str() + space);
        else if (line == "EDGE") board.at(board.seconds() + 0.005, [&](double) { board.setPin(8, true); return -1; });
        else if (line == "PWM")
        {
            measuring = true;
            board.at(board.seconds(), sample);
        }
        else if (line == "PWMEND")
        {
            measuring = false;
            for (const Wave &wave : waves)
            {
                const std::string name = "pwm_" + std::to_string(wave.pin);
                const double span = wave.lastRise - wave.firstRise;
                seen[name + "_hz"] = span > 0 ? (wave.rises - 1) / span : 0;
                seen[name + "_duty"] = span > 0 ? 100 * wave.highAtRise / span : 0;
                seen[name + "_read"] = wave.samples ? 100.0 * wave.sampledHigh / wave.samples : 0;
            }
            seen["on_pin_repeated_calls"] = repeated;
        }
        else if (line == "WDT") hung = board.seconds();
        else if (line == "DONE") done = true;
        line.clear();
    });
    board.onStart([&] {
        if (hung > 0) seen["watchdog_250ms_ms"] = 1000 * (board.seconds() - hung);
    });

    while (!done && board.seconds() < 20 && board.runUntil(board.seconds() + 0.1)) {}

    int failures = 0, known = 0;
    for (const Expected &expected : EXPECTED)
    {
        const auto found = seen.find(expected.name);
        if (found == seen.end())
        {
            printf("FAILED: %s not measured\n", expected.name);
            failures++;
            continue;
        }
        const bool matches = found->second >= expected.low && found->second <= expected.high;
        const char *result = matches ? (expected.known ? "FAILED, matches now" : "ok")
                                     : (expected.known ? "known" : "FAILED");
        printf("%s: %s %g (a UNO: %g to %g)\n", result, expected.name, found->second, expected.low, expected.high);
        failures += matches == expected.known;
        known += !matches && expected.known;
    }
    printf("%d known differences, %d failures\n", known, failures);
    return failures ? 1 : 0;
}
