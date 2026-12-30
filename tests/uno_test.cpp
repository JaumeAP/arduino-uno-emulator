// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   uno_test <the .hex of tests/sketch> <optiboot_atmega328.hex>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

#include <avr_uart.h>

#include "UnoEmulator.h"

static int failures = 0;

static void check(bool right, const char *what, const std::string &seen = "")
{
    printf("%s: %s %s\n", right ? "ok" : "FAILED", what, right ? "" : seen.c_str());
    failures += !right;
}

// Optiboot: it goes straight to the program at power-on, waits a second for a
// new one after a reset, and can load one.
static void bootloader(const std::string &program, const std::string &loader)
{
    bool refused = false;
    try { UnoEmulator(program).loadBootloader(program); }
    catch (const std::runtime_error &) { refused = true; }
    check(refused, "a program is no bootloader");

    UnoEmulator board(program);
    board.loadBootloader(loader);
    std::string out;
    board.onSerial([&](uint8_t byte) { out += (char)byte; });
    board.runUntil(0.05);
    check(out == "ready\r\n", "Optiboot starts the program at power-on", out);

    out.clear();
    board.reset();
    board.runUntil(0.9);
    check(out.empty(), "it waits after a reset", out);
    board.runUntil(1.6);
    check(out == "ready\r\n", "and then starts it", out);
    out.clear();
    board.sendSerial("r");
    board.runUntil(1.7);
    check(out == "0\r\n", "the program does not see the cause", out);

    // What avrdude sends: hello, the first page is a jump to itself, goodbye.
    const auto say = [&](const std::string &bytes) {
        out.clear();
        board.sendSerial(bytes);
        board.runUntil(board.seconds() + 0.03);
        return out;
    };
    const std::string OK = "\x14\x10";
    // It blinks for 0.4 s before it listens.
    board.reset();
    board.runUntil(2.3);
    check(say("0 ") == OK, "Optiboot answers");
    check(say(std::string("U\0\0 ", 4)) == OK, "address");
    std::string page(128, '\xFF');
    page[0] = '\xFF';
    page[1] = '\xCF';
    check(say(std::string("d\0\x80" "F", 4) + page + " ") == OK, "a page");
    check(say("Q ") == OK, "goodbye");
    check(board.chip()->flash[0] == 0xFF && board.chip()->flash[1] == 0xCF, "a new program in the flash");
    out.clear();
    board.runUntil(5);
    check(out.empty() && board.chip()->pc == 0, "which runs", out);
}

// The two pins of the serial port, as something wired to them sees them.
static void serialPins(const std::string &program)
{
    UnoEmulator board(program);
    std::string out, onPin;
    board.onSerial([&](uint8_t byte) { out += (char)byte; });

    // Reads pin 1 in the middle of each bit.
    const double bit = 1 / 117647.0;
    bool reading = false;
    int bits = 0, value = 0;
    board.onPin(1, [&](bool high) {
        if (high || reading) return;
        reading = true;
        bits = value = 0;
        board.at(board.seconds() + 1.5 * bit, [&](double now) {
            if (bits == 8)
            {
                reading = false;
                onPin += board.pin(1) ? (char)value : '?'; // the stop bit
                return -1.0;
            }
            value |= board.pin(1) << bits++;
            return now + bit;
        });
    });
    board.runUntil(0.05);
    check(out == "ready\r\n" && onPin == out, "pin 1 follows the serial output", onPin);
    check(board.isOutput(1) && board.pin(1) && !board.isOutput(0) && board.pin(0), "both are high at rest");

    const auto ask = [&](const std::string &question) {
        out.clear();
        board.sendSerial(question);
        board.runUntil(board.seconds() + 0.05);
        return out;
    };
    int edges = 0;
    board.onPin(0, [&](bool) { edges++; });
    std::string answer = ask("p"); // 0x70: 0 00001110 1
    check(answer == "1\r\n" && edges == 4, "pin 0 follows the serial input", answer + std::to_string(edges));

    // Two bytes fit, and the last one waits in the shift register.
    answer = ask("lABCDE");
    check(answer == "A0B0E8\r\n", "bytes not read in time are lost", answer);

    board.setSerialRate(57600);
    answer = ask("p");
    check(answer != "1\r\n", "another rate is not understood", answer);
    board.setSerialRate(115200);
    check((answer = ask("p")) == "1\r\n", "2 % away is", answer);
    board.setSerialRate(0);

    check(ask("d").empty(), "asleep");
    board.runUntil(board.seconds() + 1);
    check((answer = ask("U")) == "awake\r\n", "pin 0 wakes the chip", answer);

    // Something wired to pin 0 takes the place of the USB chip.
    out.clear();
    const int frame = 1 << 9 | 'p' << 1;
    int sent = 0;
    board.setPin(0, true);
    board.at(board.seconds() + 0.001, [&](double now) {
        board.setPin(0, (frame >> sent) & 1);
        return ++sent < 10 ? now + bit : -1;
    });
    board.runUntil(board.seconds() + 0.05);
    check(out == "1\r\n", "a waveform on pin 0", out);
    check(ask("p").empty(), "and then USB does not get in");
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;

    bool refused = false;
    try { UnoEmulator none("missing.hex"); }
    catch (const std::runtime_error &) { refused = true; }
    check(refused, "a missing file is refused");

    // A damaged file must neither end this program nor load in part.
    std::ifstream good(argv[1]);
    std::string first;
    std::getline(good, first);
    const std::string damaged[] = {
        ":garbage\n",                 // not hexadecimal
        ":00000001FF\n",              // no data
        first + "\n:zz\n",             // damaged after good data
        first + "\n",                  // cut short: no end record
        first + "\n:0100000000FE\n",   // wrong checksum
    };
    for (const std::string &content : damaged)
    {
        std::ofstream("damaged.hex") << content;
        refused = false;
        try { UnoEmulator none("damaged.hex"); }
        catch (const std::runtime_error &) { refused = true; }
        check(refused, "a damaged file is refused", content);
    }
    std::remove("damaged.hex");

    // Nor one that does not fit in the flash: a byte at 0x8000.
    std::ofstream("big.hex") << ":01800000007F\n:00000001FF\n";
    bool tooBig = false;
    try { UnoEmulator none("big.hex"); }
    catch (const std::runtime_error &) { tooBig = true; }
    check(tooBig, "a program too big for the flash is refused");
    std::remove("big.hex");
    for (int address : {0x900, 0xFFFF})
    {
        UnoEmulator one(argv[1]);
        bool readRefused = false, writeRefused = false;
        try { one.read(address); }
        catch (const std::out_of_range &) { readRefused = true; }
        try { one.write(address, 0); }
        catch (const std::out_of_range &) { writeRefused = true; }
        check(readRefused && writeRefused, "no memory past the RAM");
    }

    UnoEmulator board(argv[1]);
    std::string out;
    board.onSerial([&](uint8_t byte) { out += (char)byte; });
    const auto ask = [&](const std::string &question) {
        out.clear();
        board.sendSerial(question);
        board.runUntil(board.seconds() + 0.05);
        return out;
    };

    int blinks = 0;
    board.onPin(13, [&](bool) { blinks++; });
    board.runUntil(0.05);
    check(out == "ready\r\n", "serial output", out);
    check(fabs(board.baudRate() / 115200 - 1) < 0.03, "baud rate");
    check(board.isOutput(13) && !board.isOutput(4) && board.hasPullUp(4), "pin modes");

    board.runUntil(1.05);
    check(blinks == 10, "LED", std::to_string(blinks));
    std::string answer = ask("m");
    check(abs(atoi(answer.c_str()) - 1050) <= 5, "millis() follows the time", answer);

    check((answer = ask("p")) == "1\r\n", "a pin in the air has its pull-up", answer);
    board.setPin(4, false);
    check((answer = ask("p")) == "0\r\n", "a pin at GND", answer);

    board.setAnalog(0, 2.5);
    answer = ask("a");
    check(abs(atoi(answer.c_str()) - 512) <= 2, "analog input", answer);

    int edges = 0;
    bool level = true;
    board.at(board.seconds() + 0.001, [&](double now) {
        board.setPin(2, level = !level);
        return ++edges < 100 ? now + 0.0001 : -1;
    });
    board.runUntil(board.seconds() + 0.05);
    check((answer = ask("e")) == "100\r\n", "every edge interrupts", answer);

    // More than the 64 bytes of simavr's queue. The program does not answer
    // them, so that it keeps up and its own buffer loses none.
    board.sendSerial(std::string(200, 'c'));
    board.runUntil(board.seconds() + 0.05);
    check((answer = ask("n")) == "200\r\n", "long serial input", answer);

    int starts = 0;
    board.onStart([&] { starts++; });
    double last = 0;
    board.at(board.seconds(), [&](double now) { last = now; return now + 0.01; });
    ask("h");
    board.runUntil(board.seconds() + 0.5);
    check(starts == 1 && board.restarts() == 1, "the watchdog restarts a stuck program", std::to_string(starts));
    check(board.seconds() - last < 0.011, "the events go on after a restart");
    check((answer = ask("p")) == "0\r\n", "and so do the pins", answer);

    board.hang();
    board.runUntil(board.seconds() + 0.5);
    check(board.restarts() == 2, "hang()", std::to_string(board.restarts()));
    check((answer = ask("p")) == "0\r\n", "it runs again after hang()", answer);

    board.measureInterruptsOff();
    board.runUntil(board.seconds() + 0.1);
    check(board.longestInterruptsOffUs() > 0 && board.longestInterruptsOffUs() < 100, "interrupts off",
          std::to_string(board.longestInterruptsOffUs()));
    check(board.untouchedRam() > 1000 && board.untouchedRam() < 2048, "untouched RAM",
          std::to_string(board.untouchedRam()));

    // -------------------------
    // THE BOARD
    // -------------------------

    // Between its thresholds an input stays as it was.
    board.setVoltage(4, 2.2);
    check((answer = ask("p")) == "0\r\n", "2.2 V after 0 V", answer);
    board.setVoltage(4, 3.3);
    check((answer = ask("p")) == "1\r\n", "3.3 V", answer);
    board.setVoltage(4, 2.2);
    check((answer = ask("p")) == "1\r\n", "2.2 V after 3.3 V", answer);
    bool noSuchPin = false;
    try { board.setPin(20, true); }
    catch (const std::out_of_range &) { noSuchPin = true; }
    check(noSuchPin, "there is no pin 20");

    board.setVoltage(6, 2);
    board.setVoltage(7, 1);
    check((answer = ask("o")) == "1\r\n", "analog comparator, higher", answer);
    board.setVoltage(7, 3);
    check((answer = ask("o")) == "0\r\n", "analog comparator, lower", answer);
    board.setVoltage(14, 3);
    check((answer = ask("u")) == "10\r\n", "ACME set with MUX3 set leaves no multiplexer", answer);

    check(abs(atoi((answer = ask("t")).c_str()) - 292) <= 2, "25 C", answer);
    board.setTemperature(85);
    check(abs(atoi((answer = ask("t")).c_str()) - 353) <= 2, "85 C", answer);

    ask("w");
    check(board.eeprom()[7] == 42 && board.eeprom()[8] == 0xFF, "the EEPROM from outside");
    board.setEeprom({0, 0, 0, 0, 0, 0, 0, 43});
    check((answer = ask("k")) == "43\r\n", "an EEPROM put in", answer);
    ask("r");

    const int before = board.restarts();
    board.reset();
    const double pressed = board.seconds();
    double restarted = 0;
    board.onStart([&] { restarted = board.seconds(); });
    board.runUntil(board.seconds() + 0.2);
    check(board.restarts() == before + 1, "the reset button", std::to_string(board.restarts()));
    check(fabs(restarted - pressed - 0.065) < 0.001, "a reset lasts 65 ms", std::to_string(restarted - pressed));
    check((answer = ask("r")) == "2\r\n", "its cause", answer);

    board.setSupply(2.5);
    blinks = 0;
    board.runUntil(board.seconds() + 1);
    check(board.restarts() == before + 1 && blinks <= 1, "a brown-out stops the board");
    check(!board.isOutput(13), "and lets the pins go");
    board.setSupply(5);
    board.runUntil(board.seconds() + 0.2);
    check((answer = ask("r")) == "4\r\n", "its cause", answer);

    board.setSupply(0);
    board.runUntil(board.seconds() + 0.1);
    board.setSupply(5);
    board.runUntil(board.seconds() + 0.2);
    check(board.restarts() == before + 3, "power off and on", std::to_string(board.restarts()));
    check((answer = ask("r")) == "1\r\n", "its cause", answer);
    check((answer = ask("k")) == "43\r\n", "it keeps the EEPROM", answer);

    // A supply that comes and goes between two looks is still a power-on.
    board.setSupply(0);
    board.setSupply(5);
    board.runUntil(board.seconds() + 0.2);
    check((answer = ask("r")) == "1\r\n", "a short cut", answer);

    board.setAnalog(0, 1.65);
    board.setSupply(3.3);
    check(abs(atoi((answer = ask("a")).c_str()) - 512) <= 2, "the supply is the analog reference", answer);
    board.setSupply(5);

    const double clockFrom = board.seconds();
    const int millisFrom = atoi(ask("m").c_str());
    board.setClockError(5000);
    board.runUntil(clockFrom + 10);
    const int counted = atoi((answer = ask("m")).c_str()) - millisFrom;
    check(abs(counted - 10050) <= 5, "a clock 0.5 % fast", std::to_string(counted));
    board.setClockError(0);

    board.sendSerial("s");
    board.runUntil(board.seconds() + 0.6);
    check((answer = ask("r")) == "8\r\n", "the watchdog resets a chip asleep for good", answer);

    // With a rate of its own the other end is a computer: it does not wait for
    // the program to listen.
    {
        UnoEmulator early(argv[1]), late(argv[1]);
        std::string fromEarly, fromLate;
        early.onSerial([&](uint8_t byte) { fromEarly += (char)byte; });
        late.onSerial([&](uint8_t byte) { fromLate += (char)byte; });
        early.setSerialRate(115200);
        early.sendSerial("p");
        late.sendSerial("p");
        early.runUntil(0.05);
        late.runUntil(0.05);
        check(fromEarly == "ready\r\n", "what comes before the program listens is lost", fromEarly);
        check(fromLate == "ready\r\n1\r\n", "without a rate it waits", fromLate);
    }

    // A pin that moves between two runs wakes the chip from power-down too.
    {
        UnoEmulator fresh(argv[1]);
        std::string text;
        fresh.onSerial([&](uint8_t byte) { text += (char)byte; });
        fresh.runUntil(0.1);
        text.clear();
        fresh.sendSerial("d");
        fresh.runUntil(0.2);
        fresh.setPin(0, false);
        fresh.runUntil(0.21);
        fresh.setPin(0, true);
        fresh.runUntil(1.2);
        check(text == "awake\r\n", "a pin that moves between two runs wakes a chip asleep", text);
    }

    // A program that leaves the watchdog on after a restart by it: the WDT of
    // 16 ms keeps restarting the board, each time after the 65 ms of the reset.
    {
        std::ofstream("wdt.hex") << ":1800000004B703FDFFCFF894A89508E10093600008E000936000FFCF11\n:00000001FF\n";
        UnoEmulator looping("wdt.hex");
        looping.runUntil(0.8);
        check(looping.restarts() >= 8, "the watchdog restarts the board again and again",
              std::to_string(looping.restarts()));
        std::remove("wdt.hex");
    }

    // An event that changes the clock is still called once a period.
    {
        UnoEmulator fresh(argv[1]);
        int calls = 0;
        fresh.at(0.1, [&](double now) {
            calls++;
            if (calls == 1) fresh.setClockError(0);
            return now + 0.01 < 1.1 ? now + 0.01 : -1;
        });
        fresh.runUntil(1.2);
        check(abs(calls - 101) <= 1, "an event that sets the clock is called once per period", std::to_string(calls));
    }

    // Asleep with the interrupts off, an interrupt does not wake the chip.
    {
        UnoEmulator fresh(argv[1]);
        std::string text;
        fresh.onSerial([&](uint8_t byte) { text += (char)byte; });
        fresh.runUntil(0.1);
        text.clear();
        fresh.sendSerial("i");
        fresh.runUntil(0.6);
        check(text == "ready\r\n" && fresh.restarts() == 1, "only the watchdog ends a sleep with the interrupts off", text);
    }

    // simavr ended the process at SBI on a bit of a register that has none.
    {
        std::ofstream("sbi.hex") << ":04000000DB9AFFCFB9\n:00000001FF\n"; // sbi PCIFR, 3
        UnoEmulator sbi("sbi.hex");
        check(sbi.runUntil(0.1), "SBI on a bit that no part has does nothing");
        std::remove("sbi.hex");
    }

    // With IVSEL the vectors are in the boot section: that of the EEPROM at byte 0x7E58.
    {
        std::ofstream("ivsel.hex") << ":1000000001E005BF02E005BF08E00FBB7894FFCF19\n:067E58002AE52EBBFFCF5E\n:00000001FF\n";
        UnoEmulator moved("ivsel.hex");
        moved.runUntil(0.001);
        check(moved.read(0x3E) == 0x5A, "IVSEL moves the vectors to the boot section");
        std::remove("ivsel.hex");
    }

    // The crystal takes 16384 of its own cycles to start, whatever CLKPR says:
    // power-down with the clock divided by 8, woken by the watchdog after 16 ms.
    {
        std::ofstream("startup.hex") << ":100000000C9434000000000000000000000000001C\n:100010000000000000000000189500000000000033\n:1000200000000000000000000000000000000000D0\n:1000300000000000000000000000000000000000C0\n:1000400000000000000000000000000000000000B0\n:1000500000000000000000000000000000000000A0\n:10006000000000000000000000E80093610003E0D1\n:100070000093610000E40093600005E003BF789402\n:0800800088950AE50EBB00C0E3\n:00000001FF\n";
        UnoEmulator divided("startup.hex");
        divided.runUntil(0.020);
        check(divided.read(0x3E) == 0x5A, "CLKPR does not slow the start of the crystal");
        std::remove("startup.hex");
    }

    // simavr stops at an empty line of a .hex.
    {
        std::ofstream("blank.hex") << ":02000000FFCF30\n\n:02000200A895BF\n:00000001FF\n";
        UnoEmulator blank("blank.hex");
        check(blank.chip()->flash[2] == 0xA8 && blank.chip()->flash[3] == 0x95, "a .hex with an empty line is loaded whole");
        std::remove("blank.hex");
    }

    // What is wired to a pin does not move with a reset or a power cut.
    {
        UnoEmulator fresh(argv[1]);
        fresh.setPin(7, true);
        fresh.setPin(8, false);
        fresh.runUntil(0.1);
        int moves = 0;
        fresh.onPin(7, [&](bool) { moves++; });
        fresh.reset();
        fresh.runUntil(0.3);
        check(moves == 0, "a reset moves no wired pin", std::to_string(moves));
        fresh.setSupply(0);
        check(!fresh.pin(8), "a grounded pin is low without supply");
    }

    // The computer uses the format and the rate that the registers say.
    {
        UnoEmulator fresh(argv[1]);
        fresh.runUntil(0.1);
        fresh.write(0xC1, fresh.read(0xC1) | 0x04); // UCSZ02: nine bits
        double fall = -1, rise = -1;
        fresh.onPin(0, [&](bool high) {
            if (high) rise = fresh.seconds();
            else if (fall < 0) fall = fresh.seconds();
        });
        const double bit = 1 / fresh.baudRate();
        fresh.sendSerial("A");
        fresh.runUntil(0.11);
        check(std::abs((rise - fall) / bit - 10) < 0.2, "a frame of nine bits", std::to_string((rise - fall) / bit));
        const double asynchronous = fresh.baudRate();
        fresh.write(0xC2, fresh.read(0xC2) | 0x40); // UMSEL00: synchronous
        check(std::abs(fresh.baudRate() / asynchronous - 4) < 0.01, "the rate of the synchronous mode",
              std::to_string(fresh.baudRate()));
    }

    // Bytes given whole, faster than they are read: DOR says that one was lost.
    {
        UnoEmulator fresh(argv[1]);
        std::string text;
        fresh.onSerial([&](uint8_t byte) { text += (char)byte; });
        fresh.runUntil(0.1);
        text.clear();
        avr_irq_t *in = avr_io_getirq(fresh.chip(), AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
        avr_raise_irq(in, 'l');
        fresh.at(0.1002, [&](double) {
            for (char byte : std::string("abcd")) avr_raise_irq(in, (uint8_t)byte);
            return -1.0;
        });
        fresh.runUntil(0.2);
        check(text == "a0b0d8\r\n", "a byte lost before being read raises DOR", text);
    }

    // An interrupt enabled with its flag up comes, also after a reset. The
    // sketch has no routine for PCINT0, so it starts the program again.
    {
        UnoEmulator fresh(argv[1]);
        const auto enable = [&] {
            fresh.write(0x6B, 0x01); // pin 8
            fresh.write(0x68, fresh.read(0x68) | 0x01);
        };
        fresh.setPin(8, false);
        fresh.runUntil(0.1);
        enable();
        fresh.runUntil(0.2);
        fresh.reset();
        fresh.runUntil(0.4);
        const int before = fresh.restarts();
        fresh.write(0x6B, 0x01);
        fresh.setPin(8, true);
        enable();
        fresh.runUntil(0.5);
        check(fresh.restarts() == before + 1, "an interrupt enabled after a reset with its flag up comes",
              std::to_string(fresh.restarts() - before));
    }

    bootloader(argv[1], argv[2]);
    serialPins(argv[1]);

    board.sendSerial("x");
    check(!board.runUntil(board.seconds() + 1), "asleep for good");

    return failures ? 1 : 0;
}
