#pragma once

// 服务器应用主入口（不含 main），负责监听端口并把连接交给线程池
class ServerApp {
public:
    ServerApp();
    ~ServerApp();

    // 阻塞运行服务器，直到出现严重错误或进程被终止
    int Run();
};

