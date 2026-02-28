#pragma once

#include <cstdint>

namespace proto {
struct Header;
}

bool SendAllClient(int fd, const void* buf, std::size_t len);
bool RecvAllClient(int fd, void* buf, std::size_t len);

bool SendHeaderClient(int fd, const proto::Header& header);
bool RecvHeaderClient(int fd, proto::Header& header);

