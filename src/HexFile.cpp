// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "HexFile.h"

#include <cctype>
#include <fstream>

bool isWholeHex(const std::string &path)
{
    std::ifstream file(path);
    std::string line;
    bool hasData = false, ended = false;
    while (std::getline(file, line))
    {
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        if (line.empty()) continue;
        // ':', then length, address, type, data and checksum, two digits a byte
        if (line[0] != ':' || line.size() < 11 || line.size() % 2 == 0 ||
            line.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return false;
        const auto byte = [&](size_t i) { return std::stoi(line.substr(1 + 2 * i, 2), nullptr, 16); };
        const size_t bytes = (line.size() - 1) / 2;
        if (bytes != (size_t)byte(0) + 5) return false;
        int sum = 0;
        for (size_t i = 0; i < bytes; i++) sum += byte(i);
        if (sum & 0xFF) return false;
        ended = byte(3) == 1;
        if (byte(3) == 0 && byte(0) > 0) hasData = true;
    }
    return hasData && ended;
}
