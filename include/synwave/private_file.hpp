// =============================================================================
// SYNWAVE - include/synwave/private_file.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Reads a file of `name = number` lines (# comments; 0x for hexadecimal) kept outside the repository. Every expected name
// has to be there exactly once and nothing else: anything less loads nothing.
#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "synwave/control_config.hpp"

namespace synwave::control::detail {

inline bool parse_named_numbers(const std::string& text, const std::vector<const char*>& names,
                                std::vector<std::uint32_t>& values) {
    std::vector<std::uint32_t> found(names.size(), 0);
    std::vector<bool> seen(names.size(), false);
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::size_t hash = line.find('#');
        const std::string content = trim(hash == std::string::npos ? line : line.substr(0, hash));
        if (content.empty()) {
            continue;
        }
        const std::size_t equals = content.find('=');
        if (equals == std::string::npos) {
            return false;
        }
        const std::string name = trim(content.substr(0, equals));
        const std::string value = trim(content.substr(equals + 1));
        if (value.empty() || value.front() < '0' || value.front() > '9') {
            return false;
        }
        const bool hex = value.rfind("0x", 0) == 0;
        char* end = nullptr;
        errno = 0;
        const unsigned long long number = std::strtoull(value.c_str(), &end, hex ? 16 : 10);
        if (*end != '\0' || errno == ERANGE || number > 0xFFFFFFFFull) {
            return false;
        }
        std::size_t index = 0;
        while (index < names.size() && name != names[index]) {
            ++index;
        }
        if (index == names.size() || seen[index]) {
            return false;
        }
        seen[index] = true;
        found[index] = static_cast<std::uint32_t>(number);
    }
    for (const bool one : seen) {
        if (!one) {
            return false;
        }
    }
    values = found;
    return true;
}

inline bool read_text_file(const std::string& path, std::string& text) {
    std::ifstream file(path);
    if (!file) {
        return false;
    }
    std::ostringstream content;
    content << file.rdbuf();
    text = content.str();
    return true;
}

}  // namespace synwave::control::detail
