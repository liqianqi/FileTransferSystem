#include <iostream>
#include <cstring>
#include <cstdlib>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "../common/config.h"
#include "../common/protocol_defs.h"
#include "protocol.h"

static int ConnectToServer(const char* server_ip) {
    int sock_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd < 0) {
        std::perror("socket");
        return -1;
    }

    sockaddr_in server_addr;
    std::memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(config::SERVER_PORT);
    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0) {
        std::cerr << "Invalid server ip: " << server_ip << std::endl;
        ::close(sock_fd);
        return -1;
    }

    if (connect(sock_fd, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) < 0) {
        std::perror("connect");
        ::close(sock_fd);
        return -1;
    }

    std::cout << "Connected to server " << server_ip << ":" << config::SERVER_PORT << std::endl;
    return sock_fd;
}

static int DoPing(const char* server_ip) {
    int sock_fd = ConnectToServer(server_ip);
    if (sock_fd < 0) {
        return 1;
    }

    proto::Header ping;
    std::memset(&ping, 0, sizeof(ping));
    ping.magic = proto::MAGIC_VALUE;
    ping.cmd = proto::CMD_PING;
    ping.flags = 0;
    ping.body_len = 0;

    if (!SendHeaderClient(sock_fd, ping)) {
        std::cerr << "Failed to send PING." << std::endl;
        ::close(sock_fd);
        return 1;
    }

    proto::Header resp;
    if (!RecvHeaderClient(sock_fd, resp)) {
        std::cerr << "Failed to receive PING_RESP." << std::endl;
        ::close(sock_fd);
        return 1;
    }

    if (resp.magic != proto::MAGIC_VALUE || resp.cmd != proto::CMD_PING_RESP) {
        std::cerr << "Invalid PING_RESP." << std::endl;
        ::close(sock_fd);
        return 1;
    }

    std::cout << "PING success." << std::endl;

    ::close(sock_fd);
    return 0;
}

static std::uint64_t HostToNet64ClientLocal(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = htonl(hi);
    lo = htonl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

static std::uint64_t NetToHost64ClientLocal(std::uint64_t value) {
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t lo = static_cast<std::uint32_t>(value & 0xffffffffu);
    hi = ntohl(hi);
    lo = ntohl(lo);
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

static std::uint64_t GetLocalFileSize(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        return 0;
    }
    if (!S_ISREG(st.st_mode)) {
        return 0;
    }
    return static_cast<std::uint64_t>(st.st_size);
}

static std::string ComputeFileHashFNV1aLocal(const std::string& path) {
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


static std::string QueryServerHash(const char* server_ip, const std::string& remote_path) {
    int sock_fd = ConnectToServer(server_ip);
    if (sock_fd < 0) {
        return "";
    }

    std::uint32_t path_len = static_cast<std::uint32_t>(remote_path.size());
    std::uint32_t path_len_net = htonl(path_len);

    proto::Header req;
    std::memset(&req, 0, sizeof(req));
    req.magic = proto::MAGIC_VALUE;
    req.cmd = proto::CMD_HASH_REQ;
    req.flags = 0;
    req.body_len = 4 + path_len;

    if (!SendHeaderClient(sock_fd, req) ||
        !SendAllClient(sock_fd, &path_len_net, sizeof(path_len_net)) ||
        !SendAllClient(sock_fd, remote_path.data(), path_len)) {
        ::close(sock_fd);
        return "";
    }

    proto::Header resp;
    if (!RecvHeaderClient(sock_fd, resp) || resp.cmd != proto::CMD_HASH_RESP || resp.body_len < 4) {
        ::close(sock_fd);
        return "";
    }

    std::uint32_t hash_len_net = 0;
    if (!RecvAllClient(sock_fd, &hash_len_net, sizeof(hash_len_net))) {
        ::close(sock_fd);
        return "";
    }
    std::uint32_t hash_len = ntohl(hash_len_net);
    std::string hash_text;
    hash_text.resize(hash_len);
    if (hash_len > 0 && !RecvAllClient(sock_fd, &hash_text[0], hash_len)) {
        ::close(sock_fd);
        return "";
    }

    ::close(sock_fd);
    return hash_text;
}

static std::string QueryServerHashWithRetry(const char* server_ip, const std::string& remote_path) {
    for (int i = 0; i < 5; ++i) {
        std::string h = QueryServerHash(server_ip, remote_path);
        if (!h.empty()) {
            return h;
        }
        usleep(100000);
    }
    return "";
}

static int EnsureParentDirsLocal(const std::string& full_path) {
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
                return -1;
            }
            continue;
        }
        if (mkdir(dir.c_str(), 0755) != 0) {
            return -1;
        }
    }
    return 0;
}

static void CollectFilesRecursiveLocal(const std::string& root, const std::string& rel_prefix, std::vector<std::string>& out_files) {
    std::string current_path = root;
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
        std::string child_full = root + "/" + child_rel;
        struct stat st;
        if (stat(child_full.c_str(), &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            CollectFilesRecursiveLocal(root, child_rel, out_files);
        } else if (S_ISREG(st.st_mode)) {
            out_files.push_back(child_rel);
        }
    }
    closedir(dir);
}

static int QueryRemoteFileList(const char* server_ip, const std::string& remote_dir, std::vector<std::string>& out_files) {
    int sock_fd = ConnectToServer(server_ip);
    if (sock_fd < 0) {
        return 1;
    }

    std::uint32_t path_len = static_cast<std::uint32_t>(remote_dir.size());
    std::uint32_t path_len_net = htonl(path_len);

    proto::Header req;
    std::memset(&req, 0, sizeof(req));
    req.magic = proto::MAGIC_VALUE;
    req.cmd = proto::CMD_LIST_REQ;
    req.flags = 0;
    req.body_len = 4 + path_len;
    if (!SendHeaderClient(sock_fd, req) ||
        !SendAllClient(sock_fd, &path_len_net, sizeof(path_len_net)) ||
        (path_len > 0 && !SendAllClient(sock_fd, remote_dir.data(), path_len))) {
        ::close(sock_fd);
        return 1;
    }

    proto::Header resp;
    if (!RecvHeaderClient(sock_fd, resp)) {
        ::close(sock_fd);
        return 1;
    }
    if (resp.cmd == proto::CMD_ERROR_RESP) {
        ::close(sock_fd);
        return 1;
    }
    if (resp.cmd != proto::CMD_LIST_RESP || resp.body_len < 4) {
        ::close(sock_fd);
        return 1;
    }

    std::uint32_t count_net = 0;
    if (!RecvAllClient(sock_fd, &count_net, sizeof(count_net))) {
        ::close(sock_fd);
        return 1;
    }
    std::uint32_t count = ntohl(count_net);

    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t len_net = 0;
        if (!RecvAllClient(sock_fd, &len_net, sizeof(len_net))) {
            ::close(sock_fd);
            return 1;
        }
        std::uint32_t len = ntohl(len_net);
        std::string rel;
        rel.resize(len);
        if (len > 0 && !RecvAllClient(sock_fd, &rel[0], len)) {
            ::close(sock_fd);
            return 1;
        }
        out_files.push_back(rel);
    }

    ::close(sock_fd);
    return 0;
}


static int DoDownload(const char* server_ip, const std::string& remote_path, const std::string& local_path) {
    if (EnsureParentDirsLocal(local_path) != 0) {
        std::cerr << "Failed to create local parent dirs for " << local_path << std::endl;
        return 1;
    }

    int sock_fd = ConnectToServer(server_ip);
    if (sock_fd < 0) {
        return 1;
    }

    std::uint32_t path_len = static_cast<std::uint32_t>(remote_path.size());
    std::uint32_t path_len_net = htonl(path_len);

    proto::Header req;
    std::memset(&req, 0, sizeof(req));
    req.magic = proto::MAGIC_VALUE;
    req.cmd = proto::CMD_DOWNLOAD_REQ;
    req.flags = 0;
    std::uint64_t resume_offset = GetLocalFileSize(local_path);
    req.body_len = 4 + path_len + 8;

    if (!SendHeaderClient(sock_fd, req)) {
        std::cerr << "Failed to send DOWNLOAD_REQ header." << std::endl;
        ::close(sock_fd);
        return 1;
    }

    if (!SendAllClient(sock_fd, &path_len_net, sizeof(path_len_net))) {
        std::cerr << "Failed to send download path length." << std::endl;
        ::close(sock_fd);
        return 1;
    }
    if (!SendAllClient(sock_fd, remote_path.data(), path_len)) {
        std::cerr << "Failed to send download path." << std::endl;
        ::close(sock_fd);
        return 1;
    }
    std::uint64_t resume_offset_net = HostToNet64ClientLocal(resume_offset);
    if (!SendAllClient(sock_fd, &resume_offset_net, sizeof(resume_offset_net))) {
        std::cerr << "Failed to send download resume offset." << std::endl;
        ::close(sock_fd);
        return 1;
    }

    std::fstream ofs(local_path.c_str(), std::ios::binary | std::ios::in | std::ios::out);
    if (!ofs.is_open()) {
        std::ofstream create_file(local_path.c_str(), std::ios::binary | std::ios::trunc);
        create_file.close();
        ofs.open(local_path.c_str(), std::ios::binary | std::ios::in | std::ios::out);
    }
    if (!ofs.is_open()) {
        std::cerr << "Failed to open local file for download: " << local_path << std::endl;
        ::close(sock_fd);
        return 1;
    }

    while (true) {
        proto::Header data_header;
        if (!RecvHeaderClient(sock_fd, data_header)) {
            break;
        }
        if (data_header.magic != proto::MAGIC_VALUE) {
            std::cerr << "Invalid magic during download." << std::endl;
            break;
        }
        if (data_header.cmd == proto::CMD_ERROR_RESP) {
            std::cerr << "Server returned error response during download." << std::endl;
            break;
        }
        if (data_header.cmd != proto::CMD_DOWNLOAD_DATA) {
            std::cerr << "Unexpected command during download: " << data_header.cmd << std::endl;
            break;
        }
        if (data_header.body_len < 8 + 4) {
            std::cerr << "DOWNLOAD_DATA body too small." << std::endl;
            break;
        }

        std::uint64_t offset_net = 0;
        std::uint32_t data_len_net = 0;

        if (!RecvAllClient(sock_fd, &offset_net, sizeof(offset_net))) {
            std::cerr << "Failed to read download offset." << std::endl;
            break;
        }
        if (!RecvAllClient(sock_fd, &data_len_net, sizeof(data_len_net))) {
            std::cerr << "Failed to read download data length." << std::endl;
            break;
        }

        std::uint64_t offset = NetToHost64ClientLocal(offset_net);
        std::uint32_t data_len = ntohl(data_len_net);

        if (data_len == 0 || data_len > static_cast<std::uint32_t>(config::BUFFER_SIZE)) {
            std::cerr << "Invalid download data length: " << data_len << std::endl;
            break;
        }
        if (8 + 4 + data_len != data_header.body_len) {
            std::cerr << "DOWNLOAD_DATA body_len mismatch." << std::endl;
            break;
        }

        std::string buffer;
        buffer.resize(data_len);
        if (!RecvAllClient(sock_fd, &buffer[0], data_len)) {
            std::cerr << "Failed to read download data bytes." << std::endl;
            break;
        }

        ofs.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
        ofs.write(buffer.data(), static_cast<std::streamsize>(data_len));
        if (!ofs) {
            std::cerr << "Failed to write to local file." << std::endl;
            break;
        }
    }

    ofs.close();
    ::close(sock_fd);
    std::string local_hash = ComputeFileHashFNV1aLocal(local_path);
    std::string server_hash = QueryServerHashWithRetry(server_ip, remote_path);
    if (local_hash.empty() || server_hash.empty() || local_hash != server_hash) {
        std::cerr << "Download hash verify failed. local=" << local_hash << " server=" << server_hash << std::endl;
        return 1;
    }
    std::cout << "Download finished and hash verify success: " << local_hash << std::endl;
    return 0;
}


static int DoDownloadDir(const char* server_ip, const std::string& remote_dir, const std::string& local_dir) {
    struct stat st;
    if (stat(local_dir.c_str(), &st) != 0) {
        if (mkdir(local_dir.c_str(), 0755) != 0) {
            std::cerr << "Failed to create local dir: " << local_dir << std::endl;
            return 1;
        }
    }

    std::vector<std::string> files;
    if (QueryRemoteFileList(server_ip, remote_dir, files) != 0) {
        std::cerr << "Failed to query remote file list for dir: " << remote_dir << std::endl;
        return 1;
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        std::string remote_path = remote_dir.empty() ? files[i] : (remote_dir + "/" + files[i]);
        std::string local_path = local_dir + "/" + files[i];
        int rc = DoDownload(server_ip, remote_path, local_path);
        if (rc != 0) {
            return rc;
        }
    }
    std::cout << "Download directory success, files: " << files.size() << std::endl;
    return 0;
}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cout << "Usage:\n";
        std::cout << "  " << argv[0] << " <server_ip> ping\n";
        std::cout << "  " << argv[0] << " <server_ip> download <remote_name> <local_path>\n";
        std::cout << "  " << argv[0] << " <server_ip> download_dir <remote_dir> <local_dir>\n";
        return 1;
    }

    const char* server_ip = argv[1];
    std::string cmd = argv[2];

    if (cmd == "ping") {
        return DoPing(server_ip);
    } else if (cmd == "download") {
        if (argc < 5) {
            std::cerr << "download requires <remote_name> <local_path>" << std::endl;
            return 1;
        }
        std::string remote_name = argv[3];
        std::string local_path = argv[4];
        return DoDownload(server_ip, remote_name, local_path);
    } else if (cmd == "download_dir") {
        if (argc < 5) {
            std::cerr << "download_dir requires <remote_dir> <local_dir>" << std::endl;
            return 1;
        }
        return DoDownloadDir(server_ip, argv[3], argv[4]);
    } else {
        std::cerr << "Unknown command: " << cmd << std::endl;
        return 1;
    }
}


