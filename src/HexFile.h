// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// Whether the file is whole Intel HEX with some data in it. simavr ends the
// program on a file it cannot use, and loads a damaged one up to the damage.
bool isWholeHex(const std::string &path);
