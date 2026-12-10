// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace nbt { namespace hbtd {

typedef std::vector<uint8_t> Bytes;

inline uint16_t le16(const Bytes& b, size_t i) { return b[i] | (uint16_t(b[i+1]) << 8); }
inline uint32_t le32(const Bytes& b, size_t i) { return le16(b, i) | (uint32_t(le16(b, i+2)) << 16); }
inline void put16(Bytes& b, uint16_t v) { b.push_back(v & 255); b.push_back(v >> 8); }
inline void put32(Bytes& b, uint32_t v) { put16(b, v & 65535); put16(b, v >> 16); }

inline uint64_t nowMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

inline std::runtime_error systemError(const std::string& action) {
    return std::runtime_error(action + ": " + strerror(errno));
}

inline uint16_t checksum(const uint8_t* data, size_t size) {
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        crc ^= uint16_t(data[i]) << 8;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ (crc & 0x8000 ? 0x1021 : 0);
    }
    return crc;
}

// CHBTracePackager uses a big-endian envelope length and CRC. The header
// inside the envelope contains the message type, subtype and LE body length.
inline Bytes packet(uint8_t type, uint8_t sub, const Bytes& body) {
    const size_t n = body.size() + 4;
    Bytes bytes;
    bytes.push_back(0x80);
    bytes.push_back(n >> 8);
    bytes.push_back(n & 255);
    bytes.push_back(type);
    bytes.push_back(sub);
    put16(bytes, body.size());
    bytes.insert(bytes.end(), body.begin(), body.end());
    const uint16_t crc = checksum(&bytes[3], n);
    bytes.push_back(crc >> 8);
    bytes.push_back(crc & 255);
    return bytes;
}

struct Message {
    uint8_t type, sub;
    Bytes body;
};

class Connection {
public:
    explicit Connection(unsigned port) : fd_(socket(AF_INET, SOCK_STREAM, 0)), cursor_(0) {
        if (fd_ == -1) throw systemError("HBTD socket");
        try {
            const int flags = fcntl(fd_, F_GETFL);
            if (flags == -1 || fcntl(fd_, F_SETFL, flags | O_NONBLOCK) == -1)
                throw systemError("HBTD nonblocking socket");
            sockaddr_in address = {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            address.sin_port = htons(port);
            if (connect(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
                if (errno != EINPROGRESS) throw systemError("HBTD connect");
                wait(POLLOUT, nowMs() + 1200);
                int error = 0;
                socklen_t len = sizeof(error);
                if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, &error, &len) == -1) throw systemError("HBTD connect status");
                if (error) { errno = error; throw systemError("HBTD connect"); }
            }
        } catch (...) {
            close(fd_);
            throw;
        }
    }
    ~Connection() { close(fd_); }

    void sendMessage(uint8_t type, uint8_t sub, const Bytes& body) {
        const Bytes bytes = packet(type, sub, body);
        const uint64_t until = nowMs() + 1000;
        size_t sent = 0;
        while (sent < bytes.size()) {
            wait(POLLOUT, until);
            const ssize_t count = send(fd_, &bytes[sent], bytes.size() - sent, 0);
            if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            if (count <= 0) throw systemError("HBTD write");
            sent += count;
        }
    }

    Message readMessage(uint64_t until) {
        for (;;) {
            while (readByte(until) != 0x80) {}
            const size_t hi = readByte(until);
            const size_t n = (hi << 8) | readByte(until);
            if (n < 4 || n > 8192) continue;
            Bytes contents(n);
            for (size_t i = 0; i < n; ++i) contents[i] = readByte(until);
            const uint16_t crcHi = readByte(until);
            const uint16_t crc = (crcHi << 8) | readByte(until);
            if (checksum(&contents[0], n) != crc || le16(contents, 2) != n - 4) continue;
            Message message;
            message.type = contents[0];
            message.sub = contents[1];
            message.body.assign(contents.begin() + 4, contents.end());
            return message;
        }
    }

private:
    Connection(const Connection&);
    Connection& operator=(const Connection&);

    void wait(short events, uint64_t until) const {
        for (;;) {
            const uint64_t now = nowMs();
            if (now >= until) throw std::runtime_error("HBTD reply timed out");
            pollfd entry = {fd_, events, 0};
            const int result = poll(&entry, 1, (int)(until - now));
            if (result > 0) return;
            if (!result) throw std::runtime_error("HBTD reply timed out");
            if (errno != EINTR) throw systemError("HBTD poll");
        }
    }

    uint8_t readByte(uint64_t until) {
        while (cursor_ == buffer_.size()) {
            wait(POLLIN, until);
            uint8_t bytes[4096];
            const ssize_t count = recv(fd_, bytes, sizeof(bytes), 0);
            if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            if (!count) throw std::runtime_error("HBTD connection closed");
            if (count < 0) throw systemError("HBTD read");
            buffer_.assign(bytes, bytes + count);
            cursor_ = 0;
        }
        return buffer_[cursor_++];
    }

    int fd_;
    Bytes buffer_;
    size_t cursor_;
};

} }
