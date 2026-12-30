// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#include "HexFile.h"

#include <cctype>
#include <fstream>

std::map<uint32_t, uint8_t> readHex(const std::string &path)
{
    std::ifstream file(path);
    std::string line;
    std::map<uint32_t, uint8_t> data;
    uint32_t base = 0;
    bool ended = false;
    while (std::getline(file, line))
    {
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        if (line.empty()) continue;
        // ':', then length, address, type, data and checksum, two digits a byte
        if (line[0] != ':' || line.size() < 11 || line.size() % 2 == 0 ||
            line.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return {};
        const auto byte = [&](size_t i) { return std::stoi(line.substr(1 + 2 * i, 2), nullptr, 16); };
        const size_t bytes = (line.size() - 1) / 2;
        if (bytes != (size_t)byte(0) + 5) return {};
        int sum = 0;
        for (size_t i = 0; i < bytes; i++) sum += byte(i);
        if (sum & 0xFF) return {};
        const int type = byte(3);
        ended = type == 1;
        if (type == 0)
            for (int i = 0; i < byte(0); i++) data[base + ((byte(1) << 8 | byte(2)) + i)] = (uint8_t)byte(4 + i);
        // The high part of the addresses that follow.
        if ((type == 2 || type == 4) && byte(0) == 2) base = (uint32_t)(byte(4) << 8 | byte(5)) << (type == 2 ? 4 : 16);
    }
    if (!ended) data.clear();
    return data;
}
