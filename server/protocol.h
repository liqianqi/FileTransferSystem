#pragma once

#include <cstdint>

// 尽量简单的读写工具和 PING 处理声明

namespace proto {
struct Header;
}

bool SendAll(int fd, const void* buf, std::size_t len);
bool RecvAll(int fd, void* buf, std::size_t len);

bool SendHeader(int fd, const proto::Header& header);
bool RecvHeader(int fd, proto::Header& header);

// 处理一个客户端连接的简单会话：目前只支持 PING/PING_RESP
void HandleClientSession(int client_fd);

