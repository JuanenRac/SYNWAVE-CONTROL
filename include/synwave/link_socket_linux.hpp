// =============================================================================
// SYNWAVE - include/synwave/link_socket_linux.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The sockets between the supervisor and the link program on Linux, both ends. link.sock takes one JSON line per
// message and keeps its connections; link-hb.sock is a sequenced packet socket for the heartbeat. Orders are taken from
// one connection only, of the user the server is told; when it goes, everything is disarmed. No thread of its own.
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
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <string>
#include <vector>

#include "synwave/link_service.hpp"

namespace synwave::control {

// The clock both ends compare the heartbeat with.
inline std::uint64_t monotonic_ns() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1'000'000'000u + static_cast<std::uint64_t>(now.tv_nsec);
}

inline bool parse_uid(const std::string& text, std::uint32_t& out) {
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    out = static_cast<std::uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    return true;
}

namespace detail {

inline bool local_address(const std::string& path, sockaddr_un& address) {
    address = {};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.front() != '/' || path.size() >= sizeof address.sun_path) {
        return false;
    }
    std::memcpy(address.sun_path, path.data(), path.size());
    return true;
}

inline int connect_local(const std::string& path, int kind) {
    sockaddr_un address{};
    if (!local_address(path, address)) {
        return -1;
    }
    const int fd = socket(AF_UNIX, kind | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

// A listening socket readable and writable by its user and group. What is not a socket, or one somebody still listens
// on, is left alone.
inline int listen_local(const std::string& path, int kind, std::string& error) {
    sockaddr_un address{};
    if (!local_address(path, address)) {
        error = "the socket path must be absolute and short: " + path;
        return -1;
    }
    struct stat found{};
    if (lstat(path.c_str(), &found) == 0) {
        const int probe = S_ISSOCK(found.st_mode) ? connect_local(path, kind) : -1;
        if (!S_ISSOCK(found.st_mode) || probe >= 0 || unlink(path.c_str()) != 0) {
            if (probe >= 0) {
                ::close(probe);
            }
            error = path + " is in use or is not a socket";
            return -1;
        }
    }
    const int fd = socket(AF_UNIX, kind | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0 || bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 ||
        chmod(path.c_str(), 0660) != 0 || listen(fd, 4) != 0) {
        error = "cannot create the socket " + path + ": " + std::strerror(errno);
        if (fd >= 0) {
            ::close(fd);
        }
        return -1;
    }
    return fd;
}

inline bool peer_is(int fd, uid_t uid) {
    ucred peer{};
    socklen_t size = sizeof peer;
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 && peer.uid == uid;
}

}  // namespace detail

class LinkServer {
public:
    static constexpr std::size_t kClients = 8;

    explicit LinkServer(LinkService& service, uid_t orders_uid) : service_(service), orders_uid_(orders_uid) {}
    LinkServer(const LinkServer&) = delete;
    LinkServer& operator=(const LinkServer&) = delete;
    ~LinkServer() {
        for (const Client& client : clients_) {
            ::close(client.fd);
        }
        for (const int fd : {lines_, beats_, beat_client_}) {
            if (fd >= 0) {
                ::close(fd);
            }
        }
        if (lines_ >= 0) {
            unlink((directory_ + "/link.sock").c_str());
        }
        if (beats_ >= 0) {
            unlink((directory_ + "/link-hb.sock").c_str());
        }
    }

    bool open(const std::string& directory, std::string& error) {
        directory_ = directory;
        lines_ = detail::listen_local(directory + "/link.sock", SOCK_STREAM, error);
        if (lines_ < 0) {
            return false;
        }
        beats_ = detail::listen_local(directory + "/link-hb.sock", SOCK_SEQPACKET, error);
        return beats_ >= 0;
    }

    // Waits up to `wait_ms` and handles what arrived.
    void serve_once(int wait_ms) {
        std::vector<pollfd> waiting{{lines_, POLLIN, 0}, {beats_, POLLIN, 0}, {beat_client_, POLLIN, 0}};
        for (const Client& client : clients_) {
            waiting.push_back({client.fd, POLLIN, 0});
        }
        if (poll(waiting.data(), waiting.size(), wait_ms) <= 0) {
            return;
        }
        // The heartbeat first: nothing else may delay it.
        if (waiting[2].revents != 0) {
            read_beats();
        }
        for (std::size_t i = clients_.size(); i-- > 0;) {
            if (waiting[3 + i].revents != 0 && !read_client(clients_[i])) {
                const bool gave_orders = clients_[i].orders;
                ::close(clients_[i].fd);
                clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
                if (gave_orders) {
                    service_.orders_lost();
                }
            }
        }
        if (waiting[0].revents != 0) {
            const int fd = accept4(lines_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd >= 0 && clients_.size() < kClients) {
                clients_.push_back({fd, {}, false});
            } else if (fd >= 0) {
                ::close(fd);
            }
        }
        if (waiting[1].revents != 0) {
            const int fd = accept4(beats_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd >= 0 && detail::peer_is(fd, orders_uid_)) {
                if (beat_client_ >= 0) {
                    ::close(beat_client_);
                }
                beat_client_ = fd;
            } else if (fd >= 0) {
                ::close(fd);
            }
        }
    }

private:
    struct Client {
        int fd;
        std::string pending;
        bool orders;
    };

    void read_beats() {
        std::uint8_t bytes[kBeatBytes + 1];
        const ssize_t got = recv(beat_client_, bytes, sizeof bytes, 0);
        if (got > 0) {
            service_.beat(std::span<const std::uint8_t>(bytes, static_cast<std::size_t>(got)), monotonic_ns());
        } else if (got == 0 || errno != EAGAIN) {
            ::close(beat_client_);
            beat_client_ = -1;
        }
    }

    bool read_client(Client& client) {
        char chunk[1024];
        const ssize_t got = recv(client.fd, chunk, sizeof chunk, 0);
        if (got <= 0) {
            return got < 0 && errno == EAGAIN;
        }
        client.pending.append(chunk, static_cast<std::size_t>(got));
        for (std::size_t end = client.pending.find('\n'); end != std::string::npos; end = client.pending.find('\n')) {
            const std::string line = client.pending.substr(0, end);
            client.pending.erase(0, end + 1);
            // The right to order goes to the first connection of the right user that opens a session.
            const auto request = parse_link_object(line);
            if (!client.orders && request && link_text(*request, "type") == "session.open" &&
                detail::peer_is(client.fd, orders_uid_)) {
                bool taken = false;
                for (const Client& other : clients_) {
                    taken = taken || other.orders;
                }
                client.orders = !taken;
            }
            const std::string answer = service_.handle(line, client.orders);
            if (send(client.fd, answer.data(), answer.size(), MSG_NOSIGNAL | MSG_DONTWAIT) !=
                static_cast<ssize_t>(answer.size())) {
                return false;  // a client that does not read is dropped
            }
        }
        return client.pending.size() < kLinkLineMax;
    }

    LinkService& service_;
    uid_t orders_uid_;
    std::string directory_;
    std::vector<Client> clients_;
    int lines_ = -1;
    int beats_ = -1;
    int beat_client_ = -1;
};

// The supervisor's end. It connects again on its own; an answer that does not come in time closes the connection, so a
// late one is never taken for the next question.
class LinkClient {
public:
    explicit LinkClient(std::string directory, int timeout_ms = 20, std::string name = "link.sock")
        : directory_(std::move(directory)), name_(std::move(name)), timeout_ms_(timeout_ms) {}
    LinkClient(const LinkClient&) = delete;
    LinkClient& operator=(const LinkClient&) = delete;
    ~LinkClient() {
        drop(lines_);
        drop(beats_);
    }

    std::optional<std::string> exchange(const std::string& line) {
        if (lines_ < 0) {
            lines_ = detail::connect_local(directory_ + "/" + name_, SOCK_STREAM);
        }
        const std::string out = line + "\n";
        if (lines_ < 0 || send(lines_, out.data(), out.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(out.size())) {
            drop(lines_);
            return std::nullopt;
        }
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms_);
        std::string answer;
        while (answer.size() <= kLinkLineMax) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            pollfd ready{lines_, POLLIN, 0};
            if (left <= 0 || poll(&ready, 1, static_cast<int>(left)) <= 0) {
                break;
            }
            char chunk[1024];
            const ssize_t got = recv(lines_, chunk, sizeof chunk, 0);
            if (got <= 0) {
                break;
            }
            answer.append(chunk, static_cast<std::size_t>(got));
            const std::size_t end = answer.find('\n');
            if (end != std::string::npos) {
                answer.resize(end);
                return answer;
            }
        }
        drop(lines_);
        return std::nullopt;
    }

    // Sent once; a beat that cannot go now is not kept.
    void beat(const BeatMessage& message) {
        if (beats_ < 0) {
            beats_ = detail::connect_local(directory_ + "/link-hb.sock", SOCK_SEQPACKET);
        }
        if (beats_ >= 0 && send(beats_, message.data(), message.size(), MSG_NOSIGNAL | MSG_DONTWAIT) < 0) {
            drop(beats_);
        }
    }

private:
    static void drop(int& fd) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }

    std::string directory_;
    std::string name_;
    int timeout_ms_;
    int lines_ = -1;
    int beats_ = -1;
};

}  // namespace synwave::control
