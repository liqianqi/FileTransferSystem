#pragma once

#include <cstdint>

namespace proto {

// 简单协议头部，尽量不用复杂语法
struct Header {
    std::uint32_t magic;
    std::uint16_t cmd;
    std::uint16_t flags;
    std::uint64_t body_len;
};

// 魔数常量
static const std::uint32_t MAGIC_VALUE = 0x46545331; // "FTS1"

// 命令类型
enum Command : std::uint16_t {
    CMD_PING = 1,
    CMD_PING_RESP = 2,
    CMD_UPLOAD_REQ = 10,
    CMD_UPLOAD_DATA = 11,
    CMD_DOWNLOAD_REQ = 20,
    CMD_DOWNLOAD_DATA = 21,
    CMD_RESUME_REQ = 30,
    CMD_RESUME_RESP = 31,
    CMD_HASH_REQ = 40,
    CMD_HASH_RESP = 41,
    CMD_LIST_REQ = 50,
    CMD_LIST_RESP = 51,
    CMD_ERROR_RESP = 100
};

} // namespace proto

