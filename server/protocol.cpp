#include "protocol.h"

#include <unistd.h>
#include <arpa/inet.h>
#include <iostream>
#include <cstring>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "../common/protocol_defs.h"
#include "../common/config.h"

bool SendAll(int fd, const void* buf, std::size_t len) {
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

bool RecvAll(int fd, void* buf, std::size_t len) {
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

bool SendHeader(int fd, const proto::Header& header) {
    proto::Header net = header;
    net.magic = htonl(header.magic);
    net.cmd = htons(header.cmd);
    net.flags = htons(header.flags);

    std::uint32_t hi = static_cast<std::uint32_t>(header.body_len >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(header.body_len & 0xffffffffu);
    hi = htonl(hi);
    lo = htonl(lo);
    net.body_len = (static_cast<std::uint64_t>(hi) << 32) | lo;

    return SendAll(fd, &net, sizeof(net));
}

bool RecvHeader(int fd, proto::Header& header) {
    proto::Header net;
    if (!RecvAll(fd, &net, sizeof(net))) {
        return false;
    }

    header.magic = ntohl(net.magic);
    header.cmd = ntohs(net.cmd);
    header.flags = ntohs(net.flags);

    std::uint32_t hi = static_cast<std::uint32_t>(net.body_len >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(net.body_len & 0xffffffffu);
    hi = ntohl(hi);
    lo = ntohl(lo);
    header.body_len = (static_cast<std::uint64_t>(hi) << 32) | lo;

    return true;
}

namespace {

std::uint64_t HostToNet64(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = htonl(hi);
    lo = htonl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

std::uint64_t NetToHost64(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = ntohl(hi);
    lo = ntohl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

bool EnsureBaseDir(const std::string& base_dir) {
    struct stat st;
    if (stat(base_dir.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            return true;
        }
        return false;
    }
    if (mkdir(base_dir.c_str(), 0755) != 0) {
        std::perror("mkdir");
        return false;
    }
    return true;
}

std::uint64_t GetFileSize(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        return 0;
    }
    if (!S_ISREG(st.st_mode)) {
        return 0;
    }
    return static_cast<std::uint64_t>(st.st_size);
}

std::string ComputeFileHashFNV1a(const std::string& path) {
    std::ifstream ifs(path.c_str(), std::ios::binary);
    if (!ifs.is_open()) {
        return "";
    }

    std::uint64_t hash = 1469598103934665603ull;
    const std::uint64_t prime = 1099511628211ull;
    char buf[4096];

    while (ifs) {
        ifs.read(buf, sizeof(buf));
        std::streamsize n = ifs.gcount();
        for (std::streamsize i = 0; i < n; ++i) {
            hash ^= static_cast<unsigned char>(buf[i]);
            hash *= prime;
        }
    }

    std::ostringstream oss;
    oss << std::hex << hash;
    return oss.str();
}

bool EnsureParentDirs(const std::string& full_path) {
    std::size_t pos = 0;
    while (true) {
        pos = full_path.find('/', pos + 1);
        if (pos == std::string::npos) {
            break;
        }
        std::string dir = full_path.substr(0, pos);
        if (dir.empty()) {
            continue;
        }
        struct stat st;
        if (stat(dir.c_str(), &st) == 0) {
            if (!S_ISDIR(st.st_mode)) {
                return false;
            }
            continue;
        }
        if (mkdir(dir.c_str(), 0755) != 0) {
            return false;
        }
    }
    return true;
}

void ListFilesRecursive(const std::string& root_path, const std::string& rel_prefix, std::vector<std::string>& out_files) {
    std::string current_path = root_path;
    if (!rel_prefix.empty()) {
        current_path += "/";
        current_path += rel_prefix;
    }

    DIR* dir = opendir(current_path.c_str());
    if (!dir) {
        return;
    }

    struct dirent* entry = nullptr;
    while ((entry = readdir(dir)) != nullptr) {
        const char* name = entry->d_name;
        if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) {
            continue;
        }
        std::string child_rel = rel_prefix.empty() ? std::string(name) : (rel_prefix + "/" + name);
        std::string child_full = root_path + "/" + child_rel;

        struct stat st;
        if (stat(child_full.c_str(), &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            ListFilesRecursive(root_path, child_rel, out_files);
        } else if (S_ISREG(st.st_mode)) {
            out_files.push_back(child_rel);
        }
    }
    closedir(dir);
}

void SendErrorResp(int client_fd, const std::string& msg) {
    std::uint32_t msg_len = static_cast<std::uint32_t>(msg.size());
    std::uint32_t msg_len_net = htonl(msg_len);
    proto::Header resp;
    std::memset(&resp, 0, sizeof(resp));
    resp.magic = proto::MAGIC_VALUE;
    resp.cmd = proto::CMD_ERROR_RESP;
    resp.flags = 0;
    resp.body_len = 4 + msg_len;
    if (!SendHeader(client_fd, resp)) {
        return;
    }
    if (!SendAll(client_fd, &msg_len_net, sizeof(msg_len_net))) {
        return;
    }
    if (msg_len > 0) {
        SendAll(client_fd, msg.data(), msg_len);
    }
}

void HandlePing(int client_fd) {
    std::cout << "Received PING from client." << std::endl;
    proto::Header resp;
    std::memset(&resp, 0, sizeof(resp));
    resp.magic = proto::MAGIC_VALUE;
    resp.cmd = proto::CMD_PING_RESP;
    resp.flags = 0;
    resp.body_len = 0;

    if (!SendHeader(client_fd, resp)) {
        std::cout << "Failed to send PING_RESP." << std::endl;
    }
}

void HandleDownload(int client_fd, const proto::Header& first_header) {
    if (first_header.body_len < 4) {
        std::cout << "DOWNLOAD_REQ body too small." << std::endl;
        return;
    }

    std::uint32_t path_len_net = 0;
    if (!RecvAll(client_fd, &path_len_net, sizeof(path_len_net))) {
        std::cout << "Failed to read download path length." << std::endl;
        return;
    }
    std::uint32_t path_len = ntohl(path_len_net);
    if (path_len == 0 || path_len > 4096) {
        std::cout << "Invalid download path length: " << path_len << std::endl;
        return;
    }

    std::string filename;
    filename.resize(path_len);
    if (!RecvAll(client_fd, &filename[0], path_len)) {
        std::cout << "Failed to read download path." << std::endl;
        return;
    }

    std::uint64_t start_offset = 0;
    if (first_header.body_len >= 4 + path_len + 8) {
        std::uint64_t offset_net = 0;
        if (!RecvAll(client_fd, &offset_net, sizeof(offset_net))) {
            std::cout << "Failed to read download resume offset." << std::endl;
            return;
        }
        start_offset = NetToHost64(offset_net);
    }

    const std::string base_dir = "server_files";
    std::string full_path = base_dir + "/" + filename;

    std::ifstream ifs(full_path.c_str(), std::ios::binary);
    if (!ifs.is_open()) {
        std::cout << "Failed to open file for read: " << full_path << std::endl;
        SendErrorResp(client_fd, "file not found");
        return;
    }

    ifs.seekg(0, std::ios::end);
    std::uint64_t file_size = static_cast<std::uint64_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);

    if (start_offset > file_size) {
        start_offset = 0;
    }
    ifs.seekg(static_cast<std::streamoff>(start_offset), std::ios::beg);

    std::uint64_t offset = start_offset;
    char buffer[config::BUFFER_SIZE];

    while (offset < file_size) {
        ifs.read(buffer, static_cast<std::streamsize>(config::BUFFER_SIZE));
        std::streamsize read_bytes = ifs.gcount();
        if (read_bytes <= 0) {
            break;
        }

        std::uint32_t data_len = static_cast<std::uint32_t>(read_bytes);

        proto::Header data_header;
        std::memset(&data_header, 0, sizeof(data_header));
        data_header.magic = proto::MAGIC_VALUE;
        data_header.cmd = proto::CMD_DOWNLOAD_DATA;
        data_header.flags = 0;
        data_header.body_len = 8 + 4 + data_len;

        if (!SendHeader(client_fd, data_header)) {
            std::cout << "Failed to send DOWNLOAD_DATA header." << std::endl;
            break;
        }

        std::uint64_t offset_net = HostToNet64(offset);
        std::uint32_t data_len_net = htonl(data_len);

        if (!SendAll(client_fd, &offset_net, sizeof(offset_net))) {
            std::cout << "Failed to send download offset." << std::endl;
            break;
        }
        if (!SendAll(client_fd, &data_len_net, sizeof(data_len_net))) {
            std::cout << "Failed to send download length." << std::endl;
            break;
        }
        if (!SendAll(client_fd, buffer, data_len)) {
            std::cout << "Failed to send download data." << std::endl;
            break;
        }

        offset += data_len;
    }

    std::cout << "Download finished, sent bytes: " << offset << std::endl;
}

void HandleListReq(int client_fd, const proto::Header& first_header) {
    if (first_header.body_len < 4) {
        SendErrorResp(client_fd, "LIST_REQ body too small");
        return;
    }

    std::uint32_t path_len_net = 0;
    if (!RecvAll(client_fd, &path_len_net, sizeof(path_len_net))) {
        SendErrorResp(client_fd, "read list path length failed");
        return;
    }
    std::uint32_t path_len = ntohl(path_len_net);
    if (path_len > 4096) {
        SendErrorResp(client_fd, "list path too long");
        return;
    }

    std::string remote_dir;
    remote_dir.resize(path_len);
    if (path_len > 0 && !RecvAll(client_fd, &remote_dir[0], path_len)) {
        SendErrorResp(client_fd, "read list path failed");
        return;
    }

    std::string root = "server_files";
    if (!remote_dir.empty()) {
        root += "/";
        root += remote_dir;
    }

    struct stat st;
    if (stat(root.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        SendErrorResp(client_fd, "remote directory not found");
        return;
    }

    std::vector<std::string> files;
    ListFilesRecursive(root, "", files);

    std::uint64_t body_len = 4;
    for (std::size_t i = 0; i < files.size(); ++i) {
        body_len += 4 + static_cast<std::uint32_t>(files[i].size());
    }

    proto::Header resp;
    std::memset(&resp, 0, sizeof(resp));
    resp.magic = proto::MAGIC_VALUE;
    resp.cmd = proto::CMD_LIST_RESP;
    resp.flags = 0;
    resp.body_len = body_len;
    if (!SendHeader(client_fd, resp)) {
        return;
    }

    std::uint32_t count = static_cast<std::uint32_t>(files.size());
    std::uint32_t count_net = htonl(count);
    if (!SendAll(client_fd, &count_net, sizeof(count_net))) {
        return;
    }

    for (std::size_t i = 0; i < files.size(); ++i) {
        std::uint32_t len = static_cast<std::uint32_t>(files[i].size());
        std::uint32_t len_net = htonl(len);
        if (!SendAll(client_fd, &len_net, sizeof(len_net))) {
            return;
        }
        if (len > 0 && !SendAll(client_fd, files[i].data(), len)) {
            return;
        }
    }
}

void HandleHashReq(int client_fd, const proto::Header& first_header) {
    if (first_header.body_len < 4) {
        std::cout << "HASH_REQ body too small." << std::endl;
        return;
    }

    std::uint32_t path_len_net = 0;
    if (!RecvAll(client_fd, &path_len_net, sizeof(path_len_net))) {
        return;
    }
    std::uint32_t path_len = ntohl(path_len_net);
    if (path_len == 0 || path_len > 4096) {
        return;
    }

    std::string filename;
    filename.resize(path_len);
    if (!RecvAll(client_fd, &filename[0], path_len)) {
        return;
    }

    std::string full_path = std::string("server_files/") + filename;
    std::string hash_text = ComputeFileHashFNV1a(full_path);
    std::uint32_t hash_len = static_cast<std::uint32_t>(hash_text.size());
    std::uint32_t hash_len_net = htonl(hash_len);

    proto::Header resp;
    std::memset(&resp, 0, sizeof(resp));
    resp.magic = proto::MAGIC_VALUE;
    resp.cmd = proto::CMD_HASH_RESP;
    resp.flags = 0;
    resp.body_len = 4 + hash_len;
    if (!SendHeader(client_fd, resp)) {
        return;
    }
    if (!SendAll(client_fd, &hash_len_net, sizeof(hash_len_net))) {
        return;
    }
    if (hash_len > 0) {
        SendAll(client_fd, hash_text.data(), hash_len);
    }
}

} // anonymous namespace

void HandleClientSession(int client_fd) {
    std::cout << "Client session started, fd=" << client_fd << std::endl;

    proto::Header header;
    if (!RecvHeader(client_fd, header)) {
        std::cout << "Failed to read header, closing client." << std::endl;
        ::close(client_fd);
        return;
    }

    if (header.magic != proto::MAGIC_VALUE) {
        std::cout << "Invalid magic, closing client." << std::endl;
        ::close(client_fd);
        return;
    }

    if (header.cmd == proto::CMD_PING) {
        HandlePing(client_fd);
    } else if (header.cmd == proto::CMD_DOWNLOAD_REQ) {
        HandleDownload(client_fd, header);
    } else if (header.cmd == proto::CMD_HASH_REQ) {
        HandleHashReq(client_fd, header);
    } else if (header.cmd == proto::CMD_LIST_REQ) {
        HandleListReq(client_fd, header);
    } else if (header.cmd == proto::CMD_UPLOAD_REQ || header.cmd == proto::CMD_RESUME_REQ) {
        // 出于安全考虑，服务端不再支持客户端主动上传和对应的上传续传查询
        SendErrorResp(client_fd, "upload not supported by server");
    } else {
        std::cout << "Unknown command: " << header.cmd << std::endl;
    }

    ::close(client_fd);
}

