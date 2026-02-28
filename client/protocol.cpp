#include "protocol.h"

#include <unistd.h>
#include <arpa/inet.h>
#include <iostream>
#include <cstring>

#include "../common/protocol_defs.h"

bool SendAllClient(int fd, const void* buf, std::size_t len) {
    const char* p = static_cast<const char*>(buf);
    std::size_t total = 0;
    while (total < len) {
        ssize_t n = ::send(fd, p + total, len - total, 0);
        if (n <= 0) {
            return false;
        }
        total += static_cast<std::size_t>(n);
    }
    return true;
}

bool RecvAllClient(int fd, void* buf, std::size_t len) {
    char* p = static_cast<char*>(buf);
    std::size_t total = 0;
    while (total < len) {
        ssize_t n = ::recv(fd, p + total, len - total, 0);
        if (n <= 0) {
            return false;
        }
        total += static_cast<std::size_t>(n);
    }
    return true;
}

static std::uint64_t HostToNet64Client(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = htonl(hi);
    lo = htonl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

static std::uint64_t NetToHost64Client(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = ntohl(hi);
    lo = ntohl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

bool SendHeaderClient(int fd, const proto::Header& header) {
    proto::Header net = header;
    net.magic = htonl(header.magic);
    net.cmd = htons(header.cmd);
    net.flags = htons(header.flags);
    net.body_len = HostToNet64Client(header.body_len);

    return SendAllClient(fd, &net, sizeof(net));
}

bool RecvHeaderClient(int fd, proto::Header& header) {
    proto::Header net;
    if (!RecvAllClient(fd, &net, sizeof(net))) {
        return false;
    }

    header.magic = ntohl(net.magic);
    header.cmd = ntohs(net.cmd);
    header.flags = ntohs(net.flags);
    header.body_len = NetToHost64Client(net.body_len);

    return true;
}

