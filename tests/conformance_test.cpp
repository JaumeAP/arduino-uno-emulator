// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   conformance_test <the .hex of tests/conformance>
//
// What the emulator does, against what a real UNO does (docs/fidelity-audit.md).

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
};

static const Expected EXPECTED[] = {
    {"reset_cause_at_power_on", 1, 1},
    {"reset_cause_after_watchdog", 8, 8},
    {"eeprom_after_watchdog", 77, 77},
    {"watchdog_250ms_ms", 305, 345}, // and the 65 ms of the reset
    {"cycles_10_nop", 10, 10},
    {"cycles_rcall_ret", 9, 9},
    {"cycles_mul", 3, 3},
    {"cycles_lds_sts", 4, 4},
    {"cycles_push_pop", 4, 4},
    {"cycles_lpm", 3, 3},
    {"timer_stopped_keeps_count", 1000, 1010},
    {"timer_ctc_flags", 2, 2}, // OCF1A without TOV1
    {"timer_compare_buffered", 0, 0},
    {"timer2_phase_correct_half_us", 4078, 4082},
    {"toggle_by_pin_register", 1, 1},
    {"adc_1v_avcc", 203, 207},
    {"adc_0v55_internal", 508, 516},
    {"adc_bandgap", 223, 227},
    {"adc_ground", 0, 1},
    {"adc_temperature", 260, 400}, // 314 mV at 25 C
    {"adc_100_reads_us", 10400, 12000},
    {"eeprom_10_writes_us", 30000, 40000},
    {"uart_200_bytes_9600_us", 204000, 212000},
    {"twi_nobody_answers", 2, 2},
    {"pin_change_interrupts", 1, 1},
    {"input_capture_flag", 1, 1},
    {"millis_with_timer0_off", 0, 1},
    {"power_down_woken_by_watchdog", 1, 1},
    {"power_save_woken_by_timer2", 1, 1},
    {"extended_standby_woken_by_timer2", 1, 1},
    {"int0_low_level_flag", 0, 0},
    {"fast_pwm_at_top_changes", 0, 0},
    {"sleep_without_enable_us", 0, 20},
    // Times are from the write on, and include the loop that waits.
    {"spi_f2_cycles", 16, 28},
    {"spi_f16_cycles", 128, 142},
    {"spi_f128_cycles", 1024, 1038},
    {"spi_loop_all_modes", 8, 8},
    {"spi_collision", 1, 1},
    {"spi_first_byte_stays", 1, 1},
    {"spi_stopped_by_prr", 0, 0},
    {"spi_register_closed", 1, 1},
    {"spi_goes_on", 1, 1},
    {"spi_goes_on_data", 0x77, 0x77},
    {"spi_loses_the_bus", 1, 1},
    {"spi_slave_receives", 0x5C, 0x5C},
    {"spi_slave_sends", 0xA6, 0xA6},
    {"adc_by_timer0_in_200ms", 194, 197},
    {"adc_by_timer1_cycles", 1728, 1745},
    {"adc_by_pin_2", 1, 1},
    {"adc_stopped_by_prr", 1, 1},
    {"adc_goes_on", 1, 1},
    // 1 of the match, up to 1 of the NOP, 4, JMP 3, PUSH 2 and LDS 2
    {"interrupt_response", 11, 14},
    {"top_below_the_counter", 1, 1},
    {"late_enable_interrupts", 1, 1},
    {"eeprom_ready_interrupts", 3, 3},
    {"pulse_in_us", 498, 502},
    {"twi_address_us", 110, 160}, // Wire polls for the stop each 10 us
    // 29 bits of 10 us, and the loop of Wire that waits
    {"twi_two_bytes_us", 290, 340},
    {"twi_error", 0, 0},
    {"twi_read_us", 290, 340},
    {"twi_device", 1121, 1121},
    {"twi_device_stops", 3, 3},
    {"twi_slow_start", 0x08, 0x08},
    {"twi_slow_address", 0x18, 0x18},
    {"twi_slow_data", 0x28, 0x28},
    {"spi_device", 0x42, 0x42},
    // The test is the other master of the bus.
    {"twi_slave_1", 0x60, 0x60},
    {"twi_slave_2", 0x80, 0x80},
    {"twi_slave_3", 0xA0, 0xA0},
    {"twi_slave_4", 0xA8, 0xA8},
    {"twi_slave_5", 0xC0, 0xC0},
    {"twi_slave_6", 0x70, 0x70},
    {"twi_slave_7", 0x90, 0x90},
    {"twi_slave_8", 0xA0, 0xA0},
    {"twi_slave_got", 0xB6, 0xB6},
    {"twi_slave_acks", 5, 5},
    {"twi_slave_sent", 0x5A, 0x5A},
    {"twi_arbitration_lost", 0x38, 0x38},
    // Pin 1 wired to pin 0, at 1 Mbit/s
    {"uart_spi_cycles", 128, 142},
    {"uart_spi_byte", 0xC3, 0xC3},
    {"uart_sync_cycles", 150, 200},
    {"uart_sync_byte", 0x5B, 0x5B},
    {"uart_sync_slave_byte", 0x96, 0x96},
    {"woken_by_edge", 1, 1},
    {"prescaler_without_enable", 0, 0},
    {"prescaler_divide_by_8", 3, 3},
    {"prescaler_eeprom_write_us", 380, 520},
    {"pull_ups_off", 0, 0},
    {"pull_ups_on", 1, 1},
    {"disabled_digital_input", 0, 0},
    {"enabled_digital_input", 1, 1},
    {"eeprom_write_only", 0x30, 0x30},
    {"eeprom_write_only_us", 1600, 2100},
    {"eeprom_erase_only", 0xFF, 0xFF},
    {"watchdog_enable_sequence", 1, 1},
    {"vectors_without_enable", 0, 0},
    {"vectors_moved", 2, 2},
    {"temp_high_byte_alone", 0x1234, 0x1234},
    {"temp_shared", 0x5678, 0x5678},
    {"temp_compare_read", 0x1111, 0x1111},
    {"icr1_write_without_top", 0x0456, 0x0456},
    {"forced_compare_pin", 1, 1},
    {"forced_compare_flag", 0, 0},
    {"compare_blocked_by_write", 0, 0},
    {"tsm_holds_timer", 0, 0},
    {"tsm_released", 1, 1},
    {"pin_change_on_output", 1, 1},
    {"int1_rising", 1, 1},
    {"int1_not_falling", 0, 0},
    {"watchdog_without_sequence", 0x28, 0x28},
    {"adc_left_adjusted", 52, 60},
    {"adc_flag", 1, 1},
    {"adc_flag_cleared", 0, 0},
    {"forced_compare_1_pin", 1, 1},
    {"forced_compare_1_count", 100, 100},
    {"eeprom_read_halt", 6, 6},
    {"eeprom_write_halt", 6, 6},
    {"watchdog_interrupt_clears_wdie", 0x08, 0x08},
    {"adlar_at_once", 1, 1},
    {"uart_complete", 1, 1},
    {"uart_complete_cleared", 0, 0},
    {"spi_collision", 1, 1},
    {"spi_flags", 0xC0, 0xC0},
    {"spi_flags_after_read", 0, 0},
    {"twi_write_collision", 1, 1},
    {"eeprom_address_while_writing", 104, 104},
    {"uart_receiver_off", 0, 0},
    {"comparator_above", 1, 1},
    {"comparator_below", 0, 0},
    {"comparator_no_falling_flag", 0, 0},
    {"comparator_rising_flag", 1, 1},
    {"comparator_multiplexed", 0, 0},
    {"adc_channel_locked", 1000, 1023},
    {"sleep_without_enable", 1, 1},
    {"noise_reduction_converts", 1, 1},
    {"noise_reduction_stops_timer0", 1, 1},
    {"pin_change_disabled_input", 0, 0},
    {"on_pin_repeated_calls", 0, 0},
    // PWM of analogWrite(pin, 64): the rate, and the share of the time high as
    // onPin() tells it and as pin() reads it.
    {"pwm_3_hz", 475, 505},
    {"pwm_3_duty", 23, 27},
    {"pwm_3_read", 23, 27},
    {"pwm_5_hz", 950, 1005},
    {"pwm_5_duty", 23, 27},
    {"pwm_5_read", 23, 27},
    {"pwm_6_hz", 950, 1005},
    {"pwm_6_duty", 23, 27},
    {"pwm_6_read", 23, 27},
    {"pwm_9_hz", 475, 505},
    {"pwm_9_duty", 23, 27},
    {"pwm_9_read", 23, 27},
    {"pwm_10_hz", 475, 505},
    {"pwm_10_duty", 23, 27},
    {"pwm_10_read", 23, 27},
    {"pwm_11_hz", 475, 505},
    {"pwm_11_duty", 23, 27},
    {"pwm_11_read", 23, 27},
};

struct Wave
{
    int pin, level = -1, rises = 0, samples = 0, sampledHigh = 0;
    double firstRise = 0, lastRise = 0, rose = 0, high = 0, highAtRise = 0;
};

// The test as a master of the I2C bus, on pins 18 (SDA) and 19 (SCL): a list of
// moves, one each 5 us. Both lines are open drain, and it waits for SCL to rise.
struct Master
{
    UnoEmulator *board;
    std::string moves; // D d: SDA released or low; C c: SCL; s: reads SDA
    std::string read;
    size_t next = 0;

    void start() { moves += "DCdc"; }
    void stop() { moves += "dCD"; }
    void bit(bool one) { moves += one ? "DCc" : "dCc"; }
    void write(int byte)
    {
        for (int i = 7; i >= 0; i--) bit((byte >> i) & 1);
        moves += "DCsc"; // the acknowledge
    }
    void receive()
    {
        for (int i = 0; i < 8; i++) moves += "DCsc";
        bit(true); // no more
    }
    double step(double now)
    {
        if (next && moves[next - 1] == 'C' && !board->pin(19)) return now + 0.000005;
        if (next == moves.size()) return -1;
        const char move = moves[next++];
        if (move == 's') read += board->pin(18) ? '1' : '0';
        else board->setPin(move == 'D' || move == 'd' ? 18 : 19, move == 'D' || move == 'C');
        return now + 0.000005;
    }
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
    board.setPin(2, true);
    // At 0x42: it keeps what it gets, plus one, and gives it back.
    std::vector<uint8_t> kept;
    size_t given = 0;
    UnoEmulator::I2cDevice device;
    device.start = [&](bool) { given = 0; };
    device.write = [&](uint8_t byte) { kept.push_back(byte + 1); return true; };
    device.read = [&] { return given < kept.size() ? kept[given++] : (uint8_t)0xFF; };
    device.stop = [&] { seen["twi_device_stops"]++; };
    board.addI2cDevice(0x42, device);

    // What the sketch asks to be wired.
    bool looped = false, pulses = false;
    board.onPin(11, [&](bool high) { if (looped) board.setPin(12, high); });
    bool serialLooped = false, clocking = false;
    board.onPin(1, [&](bool high) { if (serialLooped) board.setPin(0, high); });
    Master master = {&board, {}, {}};
    master.start(), master.write(0x66), master.write(0xA5), master.stop();
    master.start(), master.write(0x67), master.receive(), master.stop();
    master.start(), master.write(0x00), master.write(0x11), master.stop();
    int clocks = 0, slaveSent = 0;
    const UnoEmulator::Event asMaster = [&](double now) {
        const int bit = clocks / 2;
        if (bit == 8)
        {
            seen["spi_slave_sends"] = slaveSent;
            board.setPin(10, true);
            return -1.0;
        }
        if (clocks % 2 == 0) board.setPin(11, (0x5C >> (7 - bit)) & 1);
        else slaveSent = slaveSent << 1 | board.pin(12);
        board.setPin(13, clocks++ % 2);
        return now + 0.000002;
    };
    const auto soon = [&](double delay, std::function<void()> action) {
        board.at(board.seconds() + delay, [action](double) { action(); return -1; });
    };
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
        else if (line == "LOOP") board.setPin(12, board.pin(11)), looped = true;
        else if (line == "SELECT") looped = false, soon(0.001, [&] { board.setPin(10, false); });
        else if (line == "SLAVE") soon(0.001, [&] { board.at(board.seconds(), asMaster); });
        else if (line == "PIN2" || line == "WAKE")
        {
            soon(0.002, [&] { board.setPin(2, false); });
            soon(0.004, [&] { board.setPin(2, true); });
        }
        else if (line == "PULSE")
        {
            pulses = true;
            board.at(board.seconds(), [&](double now) {
                board.setPin(4, !board.pin(4));
                return pulses ? now + 0.0005 : -1;
            });
        }
        else if (line == "PULSEEND") pulses = false;
        else if (line == "MASTER")
            soon(0.001, [&] { board.at(board.seconds(), [&](double now) { return master.step(now); }); });
        else if (line == "FIGHT")
        {
            soon(0.001, [&] { board.setPin(18, false); });
            soon(0.006, [&] { board.setPin(18, true); });
        }
        else if (line == "UARTLOOP") serialLooped = true, board.setPin(0, board.pin(1));
        else if (line == "XCK")
        {
            clocking = true;
            soon(0.001, [&] {
                board.at(board.seconds(), [&](double now) {
                    board.setPin(4, !board.pin(4));
                    return clocking ? now + 0.000005 : -1;
                });
            });
        }
        else if (line == "SPIDEVICE") board.onSpi([](uint8_t byte) { return (uint8_t)(byte + 1); });
        else if (line == "UARTEND") serialLooped = clocking = false;
        else if (line == "WDT") hung = board.seconds();
        else if (line == "DONE") done = true;
        line.clear();
    });
    board.onStart([&] {
        if (hung > 0) seen["watchdog_250ms_ms"] = 1000 * (board.seconds() - hung);
    });

    while (!done && board.seconds() < 20 && board.runUntil(board.seconds() + 0.1)) {}

    // What the master read: 2 answers, the answer to the read, its byte, 2 more.
    if (master.read.size() == 13)
    {
        seen["twi_slave_acks"] = 0;
        for (int i : {0, 1, 2, 11, 12}) seen["twi_slave_acks"] += master.read[i] == '0';
        seen["twi_slave_sent"] = std::stoi(master.read.substr(3, 8), nullptr, 2);
    }

    int failures = 0;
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
        printf("%s: %s %g (a UNO: %g to %g)\n", matches ? "ok" : "FAILED", expected.name, found->second, expected.low,
               expected.high);
        failures += !matches;
    }
    printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
