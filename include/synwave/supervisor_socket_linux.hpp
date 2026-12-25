// =============================================================================
// SYNWAVE - include/synwave/supervisor_socket_linux.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The server end of the supervisor socket on Linux: a local (Unix domain) stream socket, one connection for each order.
// It has no thread of its own: the process that runs the supervisor calls serve_once() between supervision steps, so
// the supervisor is never used from two places. Who may connect is decided by the permissions of the socket file.
#pragma once

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#include "synwave/control_config.hpp"
#include "synwave/supervisor_protocol.hpp"

namespace synwave::control {

class SupervisorSocket {
public:
    SupervisorSocket() = default;
    ~SupervisorSocket() { close(); }
    SupervisorSocket(const SupervisorSocket&) = delete;
    SupervisorSocket& operator=(const SupervisorSocket&) = delete;

    // True when the socket listens, or when none is configured (listening() is false then). A path held by another
    // server or by something that is not a socket is left alone and refused; a socket nobody listens on is replaced.
    bool open(const Config& config, std::string& error) {
        close();
        const std::string& path = config.supervisor_socket;
        if (path.empty()) {
            return true;
        }
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        if (path.front() != '/' || path.size() >= sizeof addr.sun_path) {
            error = "the socket path must be absolute and short";
            return false;
        }
        std::memcpy(addr.sun_path, path.data(), path.size());
        if (!clear_stale(path, addr, error)) {
            return false;
        }
        const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd < 0 || bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
            error = "cannot create the socket " + path + ": " + std::strerror(errno);
            if (fd >= 0) {
                ::close(fd);
            }
            return false;
        }
        // The mode is set before listen(): until then every connection is refused.
        struct stat made{};
        if (chmod(path.c_str(), static_cast<mode_t>(config.supervisor_socket_mode)) != 0 ||
            lstat(path.c_str(), &made) != 0 || listen(fd, 4) != 0) {
            error = "cannot restrict the socket " + path + ": " + std::strerror(errno);
            ::close(fd);
            unlink(path.c_str());
            return false;
        }
        fd_ = fd;
        path_ = path;
        device_ = made.st_dev;
        inode_ = made.st_ino;
        timeout_ms_ = config.supervisor_socket_timeout_ms;
        return true;
    }

    bool listening() const { return fd_ >= 0; }

    // The user of the screen service. Without it nobody may order a power cycle of the screen.
    void set_hmi_uid(uid_t uid) { hmi_uid_ = uid; }

    // Waits up to `wait_ms` for a connection and answers it. True when a connection was handled.
    bool serve_once(int wait_ms, const MuteOrder& mute, const StateQuery& state = {}, const AirOrders& air = {},
                    const CeilingOrder& ceiling = {}, const ContinuityOrders& continuity = {},
                    const ExtraOrders& extra = {}) {
        if (fd_ < 0) {
            return false;
        }
        pollfd waiting{fd_, POLLIN, 0};
        if (poll(&waiting, 1, wait_ms) <= 0) {
            return false;
        }
        const int client = accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (client < 0) {
            return false;
        }
        ExtraOrders allowed = extra;
        // The screen may only be power cycled by the user its service runs as.
        ucred peer{};
        socklen_t size = sizeof peer;
        if (!hmi_uid_ || getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != *hmi_uid_) {
            allowed.power_cycle = {};
        }
        const std::string answer =
            answer_supervisor_line(read_line(client), mute, state, air, ceiling, continuity, allowed);
        // A client that left does not undo the mute.
        static_cast<void>(send(client, answer.data(), answer.size(), MSG_NOSIGNAL | MSG_DONTWAIT));
        ::close(client);
        return true;
    }

    void close() {
        if (fd_ < 0) {
            return;
        }
        ::close(fd_);
        fd_ = -1;
        // Removed only while it is still the file made here.
        struct stat now{};
        if (lstat(path_.c_str(), &now) == 0 && now.st_dev == device_ && now.st_ino == inode_) {
            unlink(path_.c_str());
        }
    }

private:
    static bool clear_stale(const std::string& path, const sockaddr_un& addr, std::string& error) {
        struct stat found{};
        if (lstat(path.c_str(), &found) != 0) {
            if (errno == ENOENT) {
                return true;
            }
            error = "cannot look at " + path + ": " + std::strerror(errno);
            return false;
        }
        if (!S_ISSOCK(found.st_mode)) {
            error = path + " exists and is not a socket";
            return false;
        }
        const int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        const bool stale = probe >= 0 &&
                           connect(probe, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 &&
                           errno == ECONNREFUSED;
        if (probe >= 0) {
            ::close(probe);
        }
        if (!stale || unlink(path.c_str()) != 0) {
            error = path + " is in use or cannot be removed";
            return false;
        }
        return true;
    }

    // The first line without its line feed; empty (so refused) when it does not arrive whole, in time and in size.
    std::string read_line(int client) const {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms_);
        std::string line;
        while (line.size() < kSupervisorLineMax) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            pollfd ready{client, POLLIN, 0};
            if (left <= 0 || poll(&ready, 1, static_cast<int>(left)) <= 0) {
                break;
            }
            char chunk[kSupervisorLineMax];
            const ssize_t got = recv(client, chunk, sizeof chunk, 0);
            if (got <= 0) {
                break;
            }
            line.append(chunk, static_cast<std::size_t>(got));
            const std::size_t end = line.find('\n');
            if (end != std::string::npos) {
                line.resize(end);
                return line;
            }
        }
        return {};
    }

    int fd_ = -1;
    std::optional<uid_t> hmi_uid_;
    std::string path_;
    dev_t device_ = 0;
    ino_t inode_ = 0;
    int timeout_ms_ = 100;
};

}  // namespace synwave::control
