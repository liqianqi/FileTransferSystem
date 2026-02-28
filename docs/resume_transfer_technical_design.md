# 断点续传技术文档（基于当前实现）

## 1. 文档目的

本文档详细说明当前文件传输系统中“断点续传 + 完整性校验”的技术实现，包含协议设计、上传/下载流程、目录传输复用策略、异常场景和优化建议。  
对应代码位置：

- 服务端：`server/protocol.cpp`
- 客户端：`client/main.cpp`
- 协议定义：`common/protocol_defs.h`

---

## 2. 需求与约束

### 2.1 目标需求

- 客户端上传文件支持断点续传
- 客户端下载文件支持断点续传
- 文件传输完成后做哈希一致性验证
- 支持目录递归传输（复用单文件续传逻辑）

### 2.2 设计约束

- 基于原生 TCP 自定义协议
- 服务端被动响应，不主动连接客户端
- 逻辑尽量直观，少用复杂语法特性

---

## 3. 协议层设计

## 3.1 公共头

每个报文都有固定头（`proto::Header`）：

- `magic`：协议魔数
- `cmd`：命令码
- `flags`：标记（当前版本未大量使用）
- `body_len`：body 字节长度

采用网络字节序传输，服务端/客户端均有 `SendHeader` / `RecvHeader` 封装。

## 3.2 与续传相关的命令

- `CMD_UPLOAD_REQ`
- `CMD_UPLOAD_DATA`
- `CMD_DOWNLOAD_REQ`
- `CMD_DOWNLOAD_DATA`
- `CMD_RESUME_REQ`
- `CMD_RESUME_RESP`
- `CMD_HASH_REQ`
- `CMD_HASH_RESP`
- `CMD_LIST_REQ` / `CMD_LIST_RESP`（目录下载时列清单）
- `CMD_ERROR_RESP`

---

## 4. 核心设计思想

## 4.1 上传续传（客户端 -> 服务端）

核心思想：**上传前先问服务器“你已有多少字节”**，客户端从该偏移继续发送。

- 客户端通过 `RESUME_REQ` 查询 `remote_path` 已有长度
- 服务端返回 `RESUME_RESP(offset)`
- 客户端把本地文件 `seekg(offset)` 后继续发 `UPLOAD_DATA`
- 服务端按 `offset` 定位写入（`seekp(offset)`）

## 4.2 下载续传（服务端 -> 客户端）

核心思想：**下载请求中带上本地已下载长度**，服务器从该偏移继续发送。

- 客户端读取本地目标文件大小 `resume_offset`
- `DOWNLOAD_REQ` body 附带该偏移
- 服务端从 `start_offset` 开始读文件并发 `DOWNLOAD_DATA`
- 客户端按块内 `offset` 写入本地文件

## 4.3 完整性校验

当前使用 **FNV-1a 64-bit** 哈希（非加密哈希，速度快）：

- 上传后：客户端计算本地 hash，并向服务器发 `HASH_REQ` 查询远端 hash，比较一致性
- 下载后：客户端再次查询服务器 hash，与本地文件 hash 比对

目录传输时，按“逐文件”执行同样的哈希校验。

---

## 5. 上传续传详细流程

```mermaid
sequenceDiagram
  participant C as Client
  participant S as Server
  C->>S: RESUME_REQ(remote_path)
  S-->>C: RESUME_RESP(server_offset)
  C->>S: UPLOAD_REQ(path,file_size)
  loop chunk传输
    C->>S: UPLOAD_DATA(offset,data_len,data)
  end
  C->>S: HASH_REQ(path)
  S-->>C: HASH_RESP(hash)
  C->>C: 比较本地hash与远端hash
```

### 5.1 客户端关键点

代码入口：`DoUpload`

- 读取本地文件总大小
- 调 `QueryResumeOffset` 获取服务端已存偏移
- 本地文件流 `seekg(resume_offset)`
- 按块发送：
  - `UPLOAD_DATA` body = `offset(8) + data_len(4) + data`
- 上传结束后做 hash 校验

### 5.2 服务端关键点

代码入口：`HandleUpload`

- 解析 `UPLOAD_REQ`：`path_len + path + file_size`
- 检查并创建父目录（`EnsureParentDirs`）
- 获取目标文件当前大小 `existing_size`
- 进入收包循环，直到达到 `file_size`
- 每块按 `offset` 定位写入

---

## 6. 下载续传详细流程

```mermaid
sequenceDiagram
  participant C as Client
  participant S as Server
  C->>C: 读取本地文件长度local_offset
  C->>S: DOWNLOAD_REQ(path,local_offset)
  loop chunk传输
    S-->>C: DOWNLOAD_DATA(offset,data_len,data)
  end
  C->>S: HASH_REQ(path)
  S-->>C: HASH_RESP(hash)
  C->>C: 比较本地hash与远端hash
```

### 6.1 客户端关键点

代码入口：`DoDownload`

- 如果本地目标文件已存在，读取大小作为 `resume_offset`
- 发送 `DOWNLOAD_REQ` 时携带该偏移
- 打开本地文件为可随机写模式
- 循环接收 `DOWNLOAD_DATA`，按 `offset` 写入
- 收流结束后执行 hash 校验

### 6.2 服务端关键点

代码入口：`HandleDownload`

- 解析路径和可选的 `start_offset`
- 若文件不存在，回 `ERROR_RESP`
- `start_offset` 超过文件大小时回退到 0
- 从 `start_offset` 读取并分块发送

---

## 7. 目录级传输如何复用续传

## 7.1 目录上传

客户端 `DoUploadDir`：

1. 递归扫描本地目录（`CollectFilesRecursiveLocal`）
2. 对每个文件调用 `DoUpload`
3. 每个文件独立进行：
   - 偏移查询
   - 续传上传
   - 哈希校验

## 7.2 目录下载

客户端 `DoDownloadDir`：

1. 发 `LIST_REQ` 向服务器获取文件相对路径清单
2. 对清单逐个调用 `DoDownload`
3. 每个文件独立续传和哈希校验

这让目录传输无需额外复杂状态机，靠单文件能力组合实现。

---

## 8. 错误处理与鲁棒性

### 8.1 已实现

- 协议魔数校验
- 路径长度边界校验（如 `> 4096`）
- 读写失败直接中止当前会话
- 文件不存在时服务端返回 `ERROR_RESP`
- 哈希查询带简单重试（客户端 `QueryServerHashWithRetry`）

### 8.2 注意事项

- 目前 `ERROR_RESP` 在客户端仅做部分处理（可进一步细化错误文案解析）
- TCP 断开后恢复依赖“重新发起命令”，属于应用层续传，设计符合预期

---

## 9. 一致性与正确性说明

## 9.1 为什么能续传

- 上传：服务端偏移由已有文件大小给出，客户端从该偏移继续发
- 下载：客户端偏移主动告知，服务端从该偏移继续发
- 块内自带 `offset`，接收方使用随机写定位，避免“只能顺序写”的局限

## 9.2 为什么能校验完整性

- 双方独立计算同一路径文件 hash
- 比较 hash 字符串，若不同则判定传输不完整或数据错误

---

## 10. 当前方案边界与风险

1. **哈希算法强度**
   - FNV-1a 适合快速完整性检测，不适合安全对抗场景
   - OTA 场景建议升级到 SHA-256 + 签名校验

2. **并发写同一路径**
   - 若多个客户端同时上传同一远端路径，可能存在覆盖竞争
   - 建议增加文件级锁（path -> mutex）

3. **续传元数据**
   - 当前主要基于“已有文件大小”判断偏移，未单独维护 `.meta` 状态文件
   - 足够简化，但对“文件被外部修改”的检测能力有限

4. **断点粒度**
   - 以字节偏移为粒度，已满足需求；但缺失块级校验链

---

## 11. OTA 场景下建议升级路线

1. **哈希升级**
   - 用 SHA-256 替换 FNV
2. **安全增强**
   - 增加客户端鉴权、TLS、包签名验证
3. **文件锁与幂等**
   - 上传同名文件加锁，避免并发覆盖
4. **元数据持久化**
   - 增加 `.meta` 文件（大小、mtime、hash、session id）
5. **失败重试策略**
   - 区分网络暂态失败与逻辑失败，制定自动重连重试策略

---

## 12. 关键结论

- 当前实现已具备可用的“断点续传 + 哈希校验 + 目录复用”能力。
- 设计简单清晰，适合作为 OTA 前置文件分发基础。
- 若进入生产或安全敏感环境，建议优先完成哈希算法升级与安全机制补强。

