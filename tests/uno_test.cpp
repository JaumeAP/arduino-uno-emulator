// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   uno_test <the .hex of tests/sketch>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

#include "UnoEmulator.h"

static int failures = 0;

static void check(bool right, const char *what, const std::string &seen = "")
{
    printf("%s: %s %s\n", right ? "ok" : "FAILED", what, right ? "" : seen.c_str());
    failures += !right;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;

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

    board.sendSerial("x");
    check(!board.runUntil(board.seconds() + 1), "asleep for good");

    return failures ? 1 : 0;
}
