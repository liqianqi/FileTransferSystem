# File Transfer System (OTA Foundation)

这是一个基于 C++17 和原生 TCP 套接字实现的高性能、安全的“仅下载”文件传输系统。
该项目最初作为 OTA (Over-The-Air) 升级系统的底层网络传输模块而设计，主要解决了大文件传输、断点续传以及一致性校验等核心难点。

## 🌟 核心特性

- **极简且安全的架构**：服务器**只允许客户端下载文件**（不支持客户端上传），严格防范恶意文件注入，适合作为固件分发中心。
- **自定义二进制协议**：基于原生 TCP，采用定长包头 `[magic][cmd][flags][body_len]` + 变长包体的经典二进制设计，彻底解决 TCP 粘包问题。
- **断点续传**：基于文件字节偏移量（`offset`）进行分块传输。即使是在下载 1GB 大模型时突然断网，重新连接后也能精准从断开的位置继续下载，不浪费一丝流量。
- **一致性校验 (FNV-1a 64-bit)**：传输完成后，客户端会自动向服务器请求文件的 Hash 值，并与本地文件进行比对，确保文件（即使经过多次断点续传）100% 完整无损坏。
- **递归目录下载**：支持一键下载服务器上的整个文件夹（包含子目录），自动复用单文件的断点续传与校验逻辑。
- **高并发线程池**：服务端采用“无锁任务队列 + 条件变量防虚假唤醒”的经典同步模型，主线程极速 `accept` 连接，工作线程并发处理 IO。

## 📂 目录结构

```text
FileTransferSystem/
├── common/             # 核心协议定义、公共配置 (端口、包大小)
├── server/             # 服务端代码 (主程序、多线程调度、协议响应)
├── client/             # 客户端代码 (命令行工具、哈希校验、协议请求)
├── docs/               # 详细的技术文档 (线程池原理、断点续传设计)
└── CMakeLists.txt      # 现代 CMake 构建脚本
```

## 🛠️ 编译与构建

系统依赖：
- Linux / POSIX 兼容系统
- C++17 编译器 (GCC 7+ / Clang 5+)
- CMake 3.10+

```bash
# 1. 在项目根目录创建并进入 build 目录
cmake -S . -B build

# 2. 编译项目 (并行编译)
cmake --build build -j
```

编译成功后，将生成两个可执行文件：
- `build/server/file_server`
- `build/client/file_client`

## 🚀 快速开始

### 1. 准备并启动服务端

服务器默认会在当前运行路径下寻找或创建 `server_files` 目录作为所有下载的根目录。

```bash
# 进入服务端构建目录
cd build/server

# 创建服务根目录并放入测试文件
mkdir -p server_files
echo "Hello OTA World!" > server_files/test.txt

# 启动服务器 (默认监听 5000 端口)
./file_server
```

### 2. 运行客户端进行下载

客户端采用类似 `git` 的子命令风格。

**测试连通性 (Ping)**
```bash
./build/client/file_client 127.0.0.1 ping
# 输出: PING success.
```

**下载单个文件**
```bash
# 格式: file_client <服务器IP> download <服务器相对路径> <本地保存路径>
./build/client/file_client 127.0.0.1 download test.txt ./my_local_test.txt
```

**下载整个目录**
```bash
# 将服务器端 server_files 下的 my_firmware_pkg 文件夹完整下载到本地 ./local_pkg
./build/client/file_client 127.0.0.1 download_dir my_firmware_pkg ./local_pkg
```

## 📚 深入学习与技术文档

为了方便学习网络编程和系统架构，我们准备了详细的中文技术解析文档，详见 `docs` 目录：
1. **[线程池技术文档](docs/thread_pool_technical_design.md)**：为什么不能每次请求都新开线程？互斥锁和条件变量是如何精妙配合的？
2. **[断点续传技术文档](docs/resume_transfer_technical_design.md)**：大文件是如何被切片的？为什么不用追加写入而是必须使用 `seekp(offset)`？

## 🛡️ 安全提示

当前系统针对内网及受信任网络设计。若部署至公网，建议后续增加：
1. **TLS 加密层**：替换原生 socket 读写，防中间人窃听。
2. **签名机制**：用 RSA/ECDSA 签名替换当前的 FNV 校验，防止固件被恶意篡改。
