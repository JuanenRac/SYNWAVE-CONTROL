// =============================================================================
// SYNWAVE - include/synwave/state_store.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// What the supervisor keeps across a restart: the first latched fault and the last configuration that was read back good.
// Two copies with a counter and a CRC-32C; the older one is written, synced and read back, so a cut while writing leaves
// the other whole. Nothing kept here gives the RF back: a restart always ends muted and disarmed, or latched.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "synwave/transmitter_state.hpp"

namespace synwave::control {

inline constexpr std::size_t kStoredDocumentMax = 64 * 1024;

struct StoredState {
    std::uint64_t counter = 0;
    std::string fault;       // empty: none latched
    std::uint32_t revision = 0;
    std::string document;    // the last good configuration
};

// Fresh: neither copy exists (a new unit). Damaged: there is something and no copy of it can be read.
enum class LoadStatus { Fresh, Loaded, Damaged };

namespace detail {

inline std::uint32_t crc32c(const std::string& data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char c : data) {
        crc ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

inline std::string encode_state(const StoredState& state) {
    std::string body = "synwave-state 1\n" + std::to_string(state.counter) + "\n" + std::to_string(state.revision) + "\n" +
                       state.fault + "\n" + std::to_string(state.document.size()) + "\n" + state.document;
    const std::uint32_t crc = crc32c(body);
    for (int shift = 24; shift >= 0; shift -= 8) {
        body += static_cast<char>((crc >> shift) & 0xFFu);
    }
    return body;
}

// The next line of `text` from `at`, without its line feed.
inline bool take_line(const std::string& text, std::size_t& at, std::string& line) {
    const std::size_t end = text.find('\n', at);
    if (end == std::string::npos) {
        return false;
    }
    line = text.substr(at, end - at);
    at = end + 1;
    return true;
}

inline bool take_number(const std::string& text, std::size_t& at, std::uint64_t& number) {
    std::string line;
    if (!take_line(text, at, line) || line.empty() || line.size() > 18 ||
        line.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    number = std::strtoull(line.c_str(), nullptr, 10);
    return true;
}

inline bool decode_state(const std::string& data, StoredState& state) {
    if (data.size() < 4) {
        return false;
    }
    const std::string body = data.substr(0, data.size() - 4);
    std::uint32_t crc = 0;
    for (std::size_t i = data.size() - 4; i < data.size(); ++i) {
        crc = (crc << 8) | static_cast<unsigned char>(data[i]);
    }
    if (crc != crc32c(body)) {
        return false;
    }
    std::size_t at = 0;
    std::string line;
    StoredState found;
    std::uint64_t revision = 0;
    std::uint64_t size = 0;
    if (!take_line(body, at, line) || line != "synwave-state 1" || !take_number(body, at, found.counter) ||
        !take_number(body, at, revision) || revision > 0xFFFFFFFFull || !take_line(body, at, found.fault) ||
        !take_number(body, at, size) || size != body.size() - at) {
        return false;
    }
    found.revision = static_cast<std::uint32_t>(revision);
    found.document = body.substr(at);
    state = found;
    return true;
}

// True when the file exists; `data` holds what could be read of it, up to a little over the largest record.
inline bool read_bytes(const std::string& path, std::string& data) {
    data.clear();
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    char chunk[4096];
    std::size_t got = 0;
    while (data.size() <= kStoredDocumentMax + 4096 && (got = std::fread(chunk, 1, sizeof chunk, file)) > 0) {
        data.append(chunk, got);
    }
    std::fclose(file);
    return true;
}

inline bool write_synced(const std::string& path, const std::string& data) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    bool ok = std::fwrite(data.data(), 1, data.size(), file) == data.size() && std::fflush(file) == 0;
#if defined(_WIN32)
    ok = ok && _commit(_fileno(file)) == 0;
#else
    ok = ok && fsync(fileno(file)) == 0;
#endif
    return std::fclose(file) == 0 && ok;
}

}  // namespace detail

class StateStore {
public:
    // `directory` has to exist. `name` keeps another record beside the state, with the same two copies.
    explicit StateStore(const std::string& directory, const std::string& name = "state")
        : paths_{directory + "/" + name + ".a", directory + "/" + name + ".b"} {}

    LoadStatus load(StoredState& state) {
        bool any = false;
        int best = -1;
        for (int i = 0; i < 2; ++i) {
            std::string data;
            StoredState one;
            const bool exists = detail::read_bytes(paths_[i], data);
            any = any || exists;
            if (exists && detail::decode_state(data, one) && (best < 0 || one.counter > state.counter)) {
                state = one;
                best = i;
            }
        }
        next_ = best == 0 ? 1 : 0;
        counter_ = best < 0 ? 0 : state.counter;
        return best >= 0 ? LoadStatus::Loaded : any ? LoadStatus::Damaged : LoadStatus::Fresh;
    }

    // Writes over the older copy and reads it back. Call load() once before. False: not saved, the other copy stands.
    bool save(StoredState state) {
        if (state.document.size() > kStoredDocumentMax || state.fault.find('\n') != std::string::npos) {
            return false;
        }
        state.counter = counter_ + 1;
        const std::string data = detail::encode_state(state);
        std::string read;
        if (!detail::write_synced(paths_[next_], data) || !detail::read_bytes(paths_[next_], read) || read != data) {
            return false;
        }
        counter_ = state.counter;
        next_ = 1 - next_;
        return true;
    }

private:
    std::string paths_[2];
    int next_ = 0;
    std::uint64_t counter_ = 0;
};

// At start, before discovery: a latched fault comes back latched, and so does a record that cannot be read. Nothing
// else is restored into the state machine: no arming and no transmission survive a restart.
inline void restore_after_restart(Transmitter& transmitter, LoadStatus status, const StoredState& state) {
    if (status == LoadStatus::Damaged) {
        transmitter.latch("STATE_UNREADABLE");
    } else if (status == LoadStatus::Loaded && !state.fault.empty()) {
        transmitter.latch(state.fault);
    } else {
        return;
    }
    transmitter.restart();
}

}  // namespace synwave::control
