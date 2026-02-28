#include "server_app.h"

#include <iostream>
#include <cstring>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#include "../common/config.h"
#include "thread_pool.h"
#include "protocol.h"

ServerApp::ServerApp() {
}

ServerApp::~ServerApp() {
}

int ServerApp::Run() {
    int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        std::perror("socket");
        return 1;
    }

    int opt = 1;
    if (setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        std::perror("setsockopt");
        ::close(listen_fd);
        return 1;
    }

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(config::SERVER_PORT);

    if (bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::perror("bind");
        ::close(listen_fd);
        return 1;
    }

    if (listen(listen_fd, config::MAX_PENDING_CONN) < 0) {
        std::perror("listen");
        ::close(listen_fd);
        return 1;
    }

    std::cout << "Server listening on port " << config::SERVER_PORT << std::endl;

    ThreadPool pool(config::THREAD_COUNT);

    while (true) {
        sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int client_fd = ::accept(listen_fd, reinterpret_cast<sockaddr*>(&client_addr), &client_len);
        if (client_fd < 0) {
            std::perror("accept");
            // 出现可恢复错误可以继续循环，这里简单处理：直接退出
            break;
        }

        pool.Enqueue(std::function<void()>([client_fd]() {
            HandleClientSession(client_fd);
        }));
    }

    ::close(listen_fd);
    return 1;
}

