// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Runs an Arduino UNO program and shows what it writes to the serial port.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

#include "UnoEmulator.h"

static int usage()
{
    fprintf(stderr, "usage: run-uno <program.hex> [--seconds N] [--high PIN] [--low PIN]\n"
                    "               [--analog INPUT VOLTS] [--send TEXT]\n"
                    "Runs 10 seconds of the board's time unless told otherwise. --send waits for\n"
                    "the program to open the serial port.\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 2 || argv[1][0] == '-') return usage();
    try
    {
        UnoEmulator board(argv[1]);
        double end = 10;
        std::string text;
        for (int i = 2; i < argc; i++)
        {
            const int left = argc - i - 1;
            if (!strcmp(argv[i], "--seconds") && left >= 1) end = atof(argv[++i]);
            else if (!strcmp(argv[i], "--high") && left >= 1) board.setPin(atoi(argv[++i]), true);
            else if (!strcmp(argv[i], "--low") && left >= 1) board.setPin(atoi(argv[++i]), false);
            else if (!strcmp(argv[i], "--send") && left >= 1) text += argv[++i];
            else if (!strcmp(argv[i], "--analog") && left >= 2)
            {
                board.setAnalog(atoi(argv[i + 1]), atof(argv[i + 2]));
                i += 2;
            }
            else return usage();
        }

        board.onSerial([](uint8_t byte) { putchar(byte); });
        board.onStart([&] { board.sendSerial(text); });
        const bool running = board.runUntil(end);
        fflush(stdout);
        fprintf(stderr, "\n%.3f s, %d restarts, %d bytes of RAM never used%s\n", board.seconds(), board.restarts(),
                board.untouchedRam(), running ? "" : ", the program stopped");
        return running ? 0 : 1;
    }
    catch (const std::exception &error)
    {
        fprintf(stderr, "run-uno: %s\n", error.what());
        return 2;
    }
}
