// =============================================================================
// SYNWAVE - include/synwave/blackbox.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The black box of the unit: the readings and events of the last minute are held in memory; a latched fault adds the
// time after it and writes one JSON-lines file, `bb-<number>-<cause>.jsonl`. At most `keep` captures stay; the oldest
// one without a keep mark (`<id>.keep`) goes first. A write that fails is counted and nothing else: it never delays the
// mute. Everything written today is simulated and says so.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace synwave::control {

struct BlackBoxLimits {
    std::uint64_t before_ms = 60000;
    std::uint64_t after_ms = 30000;
    std::uint64_t interval_ms = 100;  // one reading this often at most; events are always taken
    std::size_t max_entries = 4000;
    std::size_t keep = 50;
};

class BlackBox {
public:
    // `directory` is created if it is missing. Empty: nothing is written.
    explicit BlackBox(const std::string& directory, const BlackBoxLimits& limits = {}) : directory_(directory), limits_(limits) {
        if (directory_.empty()) {
            return;
        }
        std::error_code ignored;
        std::filesystem::create_directories(directory_, ignored);
        for (const std::string& id : captures()) {
            number_ = std::max(number_, number_of(id));
        }
    }

    // A reading: one line of JSON without its line feed.
    void sample(std::uint64_t now_ms, const std::string& json) {
        if (sampled_ && now_ms >= last_sample_ms_ && now_ms - last_sample_ms_ < limits_.interval_ms) {
            tick(now_ms);
            return;
        }
        sampled_ = true;
        last_sample_ms_ = now_ms;
        add(now_ms, json);
        tick(now_ms);
    }

    // Starts a capture. While one is open the first cause is kept and a later one is only one more line.
    void trigger(std::uint64_t now_ms, const std::string& cause) {
        add(now_ms, "{\"event\":\"fault\",\"cause\":\"" + clean(cause) + "\"}");
        if (!open_) {
            open_ = true;
            cause_ = clean(cause);
            fault_ms_ = now_ms;
            capture_ = lines_;
        }
    }

    // Closes a capture whose time after the fault has passed.
    void tick(std::uint64_t now_ms) {
        if (open_ && now_ms >= fault_ms_ && now_ms - fault_ms_ >= limits_.after_ms) {
            write(true);
        }
    }

    // An end of the program: what there is, marked as incomplete.
    void flush() {
        if (open_) {
            write(false);
        }
    }

    // The ids kept on disk, oldest first.
    std::vector<std::string> captures() const {
        std::vector<std::string> found;
        std::error_code error;
        for (std::filesystem::directory_iterator it(directory_, error), end; !error && it != end; it.increment(error)) {
            const std::filesystem::path path = it->path();
            if (path.extension() == ".jsonl" && number_of(path.stem().string()) > 0) {
                found.push_back(path.stem().string());
            }
        }
        std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) { return number_of(a) < number_of(b); });
        return found;
    }

    // Sets or clears the keep mark of a capture that exists.
    bool mark(const std::string& id, bool kept) {
        const std::vector<std::string> all = captures();
        if (std::find(all.begin(), all.end(), id) == all.end()) {
            return false;
        }
        std::error_code error;
        if (kept) {
            return static_cast<bool>(std::ofstream(file(id + ".keep")));
        }
        std::filesystem::remove(file(id + ".keep"), error);
        return !error;
    }

    const std::string& last_id() const { return last_id_; }
    bool capturing() const { return open_; }
    std::size_t write_errors() const { return errors_; }

private:
    using Line = std::pair<std::uint64_t, std::string>;

    static std::string clean(const std::string& text) {
        std::string out;
        for (const char c : text.substr(0, 40)) {
            out += (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ? c : '_';
        }
        return out;
    }

    // The number in "bb-<number>-<cause>", or 0.
    static std::uint64_t number_of(const std::string& id) {
        std::uint64_t number = 0;
        std::size_t at = 3;
        if (id.rfind("bb-", 0) != 0) {
            return 0;
        }
        while (at < id.size() && id[at] >= '0' && id[at] <= '9' && at < 18) {
            number = number * 10 + static_cast<std::uint64_t>(id[at++] - '0');
        }
        return at < id.size() && id[at] == '-' ? number : 0;
    }

    std::filesystem::path file(const std::string& name) const { return std::filesystem::path(directory_) / name; }

    void add(std::uint64_t now_ms, const std::string& json) {
        lines_.emplace_back(now_ms, json);
        while (lines_.size() > limits_.max_entries ||
               (!lines_.empty() && now_ms > lines_.front().first && now_ms - lines_.front().first > limits_.before_ms)) {
            lines_.pop_front();
        }
        if (open_ && capture_.size() < 2 * limits_.max_entries) {
            capture_.emplace_back(now_ms, json);
        }
    }

    void write(bool complete) {
        open_ = false;
        if (directory_.empty()) {
            return;
        }
        char number[24];
        std::snprintf(number, sizeof number, "%06llu", static_cast<unsigned long long>(number_ + 1));
        const std::string id = std::string("bb-") + number + "-" + cause_;
        const std::filesystem::path part = file(id + ".part");
        bool ok = false;
        {
            std::ofstream out(part, std::ios::binary | std::ios::trunc);
            out << "{\"v\":1,\"id\":\"" << id << "\",\"cause\":\"" << cause_ << "\",\"fault_ms\":" << fault_ms_
                << ",\"complete\":" << (complete ? "true" : "false") << ",\"simulated\":true}\n";
            for (const Line& line : capture_) {
                out << "{\"t_ms\":" << line.first << ",\"data\":" << line.second << "}\n";
            }
            out.flush();
            ok = static_cast<bool>(out);
        }
        std::error_code error;
        if (ok) {
            std::filesystem::rename(part, file(id + ".jsonl"), error);
        }
        if (!ok || error) {
            std::filesystem::remove(part, error);
            ++errors_;
            return;
        }
        ++number_;
        last_id_ = id;
        capture_.clear();
        prune();
    }

    void prune() {
        std::vector<std::string> all = captures();
        std::size_t count = all.size();
        std::error_code error;
        for (const std::string& id : all) {
            if (count <= limits_.keep) {
                break;
            }
            if (id != last_id_ && !std::filesystem::exists(file(id + ".keep"), error)) {
                std::filesystem::remove(file(id + ".jsonl"), error);
                --count;
            }
        }
    }

    std::string directory_;
    BlackBoxLimits limits_;
    std::deque<Line> lines_;
    std::deque<Line> capture_;
    std::string cause_;
    std::string last_id_;
    std::uint64_t fault_ms_ = 0;
    std::uint64_t last_sample_ms_ = 0;
    std::uint64_t number_ = 0;
    std::size_t errors_ = 0;
    bool open_ = false;
    bool sampled_ = false;
};

}  // namespace synwave::control
