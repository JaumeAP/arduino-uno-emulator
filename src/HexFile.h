// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <string>

// The bytes of an Intel HEX file by their address, or none if the file is not
// whole. simavr ends the program on a file it cannot use, and loads a damaged
// one up to the damage.
std::map<uint32_t, uint8_t> readHex(const std::string &path);
