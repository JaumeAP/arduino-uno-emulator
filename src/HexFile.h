// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <string>

// The bytes of an Intel HEX file by their address, or none if the file is not
// whole. What it gives is all that goes in the flash.
std::map<uint32_t, uint8_t> readHex(const std::string &path);
