/**
 * chat_app.h - 聊天应用业务逻辑层
 *
 * 本文件是整个聊天应用的核心，负责将各个基础设施组件（协程网络库、Redis、MySQL、
 * HTTP 服务器、WebSocket）串联起来，实现完整的聊天业务流程。
 *
 * 整体架构：
 *   ┌─────────┐    HTTP/WS     ┌──────────────┐
 *   │  浏览器  │ ◄──────────► │ handle_http   │ (本文件核心协程)
 *   └─────────┘               │ _connection() │
 *                              └──────┬───────┘
 *                                     │
 *                    ┌────────────────┼────────────────┐
 *                    ▼                ▼                ▼
 *              ┌──────────┐   ┌──────────────┐  ┌──────────┐
 *              │  Redis   │   │    MySQL     │  │ WS管理器  │
 *              │ (token/  │   │  (用户表)    │  │ (广播)    │
 *              │  消息)   │   │              │  │           │
 *              └──────────┘   └──────────────┘  └──────────┘
 *
 * 主要功能模块：
 *   1. 工具函数 - token 生成、密码哈希、时间格式化
 *   2. HTTP 路由 - 静态页面 / 注册 / 登录 / 消息收发 API
 *   3. WebSocket - 握手升级、实时消息循环、历史消息推送
 *   4. Keep-Alive - HTTP/1.1 持久连接支持
 *
 * 依赖关系：
 *   - coro_net.h    : 协程基础设施（Worker、AsyncRead/Write、SwitchToWorker 等）
 *   - async_redis.h : Redis 异步命令封装
 *   - async_mysql.h : MySQL 异步查询封装（通过线程池）
 *   - http_server.h : HTTP 请求/响应解析与序列化
 *   - websocket.h   : WebSocket 帧编解码、连接管理器
 *   - chat_page.h   : 嵌入式 HTML 前端页面（从本文件分离出去）
 */
#pragma once

#include "coro_net.h"
#include "async_redis.h"
#include "async_mysql.h"
#include "http_server.h"
#include "websocket.h"
#include "chat_page.h"
#include "router.h"
#include "logger.h"
#include <random>
#include <sstream>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>

// ==================== 路由注册 ====================

// 创建全局路由器实例，注册所有 HTTP 路由
inline Router create_router() {
    Router router;

    // 静态资源
    router.get("/",                "index");
    router.get("/style.css",       "static_css");
    router.get("/app.js",          "static_js");

    // API 路由
    router.post("/api/register",   "register");
    router.post("/api/login",      "login");
    router.post("/api/messages",   "get_messages");
    router.post("/api/send",       "send_message");
    router.post("/api/upload",     "upload");

    // 静态资源（通配符匹配 /uploads/* 下的文件）
    router.get("/uploads/*",       "uploaded_file");

    // WebSocket（使用通配符匹配 /ws?token=xxx）
    router.any("/ws",              "websocket");

    return router;
}

// ==================== 工具函数 ====================

/**
 * generate_token - 生成 32 位随机字符串作为用户登录 token
 *
 * 使用 thread_local 的 mt19937 随机数生成器，每个线程独立种子，
 * 从 a-z 和 0-9 的字符集中随机抽取 32 个字符拼接而成。
 *
 * 用途：用户登录成功后生成 token，存入 Redis（key: "token:<token>"，value: 用户名），
 *       后续请求通过携带 token 来验证身份。
 *
 * 安全性说明：仅用于演示，生产环境应使用加密安全的随机数生成器（如 /dev/urandom）。
 */
inline std::string generate_token() {
    static const char charset[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    static thread_local std::mt19937 rng(std::random_device{}());
    std::string token;
    token.reserve(32);
    for (int i = 0; i < 32; ++i)
        token += charset[rng() % (sizeof(charset) - 1)];
    return token;
}

/**
 * generate_uuid - 生成 UUID 格式的唯一标识符
 * 用于上传文件重命名，防止文件名冲突和路径遍历攻击
 * 格式：xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx
 */
inline std::string generate_uuid() {
    static thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<uint32_t> dist(0, 0xFFFFFFFF);

    uint32_t a = dist(rng);
    uint16_t b = dist(rng) & 0xFFFF;
    uint16_t c = (dist(rng) & 0x0FFF) | 0x4000;  // version 4
    uint16_t d = (dist(rng) & 0x3FFF) | 0x8000;  // variant 1
    uint32_t e = dist(rng);
    uint16_t f = dist(rng) & 0xFFFF;

    std::ostringstream oss;
    oss << std::hex << std::setfill('0')
        << std::setw(8) << a << "-"
        << std::setw(4) << b << "-"
        << std::setw(4) << c << "-"
        << std::setw(4) << d << "-"
        << std::setw(8) << e << std::setw(4) << f;
    return oss.str();
}

/**
 * get_file_extension - 从文件名中提取扩展名
 * 例如 "photo.jpg" → ".jpg"
 */
inline std::string get_file_extension(const std::string& filename) {
    size_t dot = filename.rfind('.');
    if (dot == std::string::npos) return "";
    return filename.substr(dot);
}

/**
 * ensure_upload_dir - 确保上传目录存在
 * 在服务器启动时调用，创建 uploads/ 目录
 */
inline void ensure_upload_dir() {
    std::filesystem::create_directories("uploads");
}

/**
 * extract_json_string - 从 JSON 字符串中提取指定 key 的 string 值
 * 简单实现，不引入第三方 JSON 库
 * 例如：extract_json_string("{\"type\":\"image\"}", "type") → "image"
 */
inline std::string extract_json_string(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\"";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + search.size());
    if (pos == std::string::npos) return "";
    pos++;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    if (pos >= json.size() || json[pos] != '"') return "";
    pos++;
    size_t end = json.find('"', pos);
    if (end == std::string::npos) return "";
    return json.substr(pos, end - pos);
}

/**
 * simple_hash - FNV-1a 哈希算法的简化实现
 *
 * FNV（Fowler-Noll-Vo）是一种非加密哈希函数，特点是实现简单、分布均匀。
 * 初始值 14695981039346656037 和乘数 1099511628211 是 FNV-1a 64 位版本的标准常量。
 *
 * 算法步骤：对每个字节先异或再乘（FNV-1a 顺序），与 FNV-1 的先乘再异或不同，
 * FNV-1a 在雪崩效应上表现更好。
 *
 * 安全性说明：不做加盐处理，不适合生产环境的密码存储，仅作为教学演示。
 */
inline uint64_t simple_hash(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;   // FNV offset basis
    for (char c : s) {
        h ^= (uint64_t)c;                  // 先异或
        h *= 1099511628211ULL;              // 再乘以 FNV prime
    }
    return h;
}

/**
 * hash_password - 将密码转换为 16 位十六进制字符串
 *
 * 调用 simple_hash 得到 64 位哈希值，再格式化为定长 16 字符的十六进制字符串，
 * 用于存入 MySQL 的 password_hash 字段。
 */
inline std::string hash_password(const std::string& password) {
    uint64_t h = simple_hash(password);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016lx", h);
    return std::string(buf);
}

/**
 * current_time_str - 获取当前时间的 "HH:MM:SS" 格式字符串
 *
 * 用于给聊天消息打上时间戳，显示在前端消息气泡的右下角。
 * 使用 localtime_r（线程安全版本）将 time_t 转换为本地时间。
 */
inline std::string current_time_str() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &t);
    return std::string(buf);
}

// ==================== 应用上下文 ====================

/**
 * AppContext - 应用运行时所需的全局资源集合
 *
 * 聚合了各个基础设施组件的指针，方便在不同业务函数间传递。
 * 每个字段的作用：
 *   - redis       : Redis 连接封装，用于 token 存取和聊天消息持久化
 *   - thread_pool : 线程池，MySQL 查询通过线程池异步执行（因为 MySQL C API 是阻塞的）
 *   - mysql_pool  : MySQL 连接池，管理多个数据库连接的复用
 *   - worker      : 协程调度的 Worker，管理 epoll 事件循环和协程恢复
 */
struct AppContext {
    WorkerRedis* redis;
    ThreadPool* thread_pool;
    MySQLPool* mysql_pool;
    Worker* worker;
};

// ==================== HTTP 连接处理协程 ====================

/**
 * handle_http_connection - 处理单个 HTTP 客户端连接的核心协程
 *
 * 这是整个应用最重要的函数，每当 accept() 接收到一个新的客户端连接时，
 * 就会启动一个此协程的实例来处理该连接上的所有请求。
 *
 * 协程执行流程：
 *   1. co_await SwitchToWorker 切换到指定 Worker 的 epoll 上下文
 *   2. 进入 Keep-Alive 循环，在同一 TCP 连接上处理多个 HTTP 请求
 *   3. 读取并解析 HTTP 请求头和请求体
 *   4. 根据请求类型分发：
 *      - WebSocket Upgrade → 进入 WebSocket 消息循环
 *      - 普通 HTTP 请求 → 匹配路由并返回响应
 *   5. 连接关闭时执行清理（从 epoll 移除 fd、关闭 socket）
 *
 * 参数说明：
 *   @param client_fd   : 客户端 socket 文件描述符（已被 accept，已设置非阻塞）
 *   @param worker      : 负责此连接的 Worker（每个 Worker 运行一个 epoll 事件循环）
 *   @param redis       : Redis 连接，用于 token 验证和消息存储
 *   @param thread_pool : 线程池，用于将阻塞的 MySQL 查询异步化
 *   @param mysql_pool  : MySQL 连接池
 *
 * 返回值：FireAndForget 类型的协程，启动后自行运行，调用者无需 co_await。
 *
 * 内存管理：协程帧在协程结束时自动销毁（FireAndForget::promise_type 中的 final_suspend
 *           返回 std::suspend_never，协程完成后自动释放）。
 */
inline FireAndForget handle_http_connection(int client_fd, Worker* worker,
                                            WorkerRedis* redis,
                                            ThreadPool* thread_pool,
                                            MySQLPool* mysql_pool)
{
    // 将协程切换到指定 Worker 的执行上下文中运行
    // SwitchToWorker 会将当前协程的 coroutine_handle 注册到 Worker 的就绪队列
    co_await SwitchToWorker{worker};

    char buf[8192];         // 读取缓冲区，单次最多读 8KB
    std::string leftover;   // 管道化请求的剩余数据：TCP 是字节流，一次 read 可能读到下一个请求的开头

    // 路由表（只初始化一次，所有协程共享）
    static Router router = create_router();

    // ===== Keep-Alive 主循环 =====
    // HTTP/1.1 默认启用 Keep-Alive，同一 TCP 连接可以串行处理多个请求
    // 每次迭代处理一个完整的 HTTP 请求-响应周期
    while (true) {
        // 将上一轮遗留的数据作为本轮起始内容
        std::string raw = std::move(leftover);
        leftover.clear();

        // ----- 阶段 1：读取完整的 HTTP 请求头 -----
        // HTTP 请求头以 "\r\n\r\n" 结尾，循环读取直到找到这个标记
        while (raw.find("\r\n\r\n") == std::string::npos) {
            // AsyncRead: 协程异步读取，内部通过 epoll EPOLLIN 事件触发恢复
            ssize_t n = co_await AsyncRead(client_fd, buf, sizeof(buf) - 1);
            if (n <= 0) {
                // EAGAIN/EWOULDBLOCK: 非阻塞 socket 暂无数据，继续等待
                // EINTR: 被信号中断，重试
                if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                    continue;
                // n == 0: 对端关闭连接；其他负值: 真正的错误
                goto cleanup;
            }
            raw.append(buf, n);
        }

        {
            // ----- 阶段 2：解析 HTTP 请求 -----
            HttpRequest req;
            if (!req.parse(raw)) goto cleanup;  // 解析失败，关闭连接

            // 计算完整请求的总长度（请求头 + 请求体）
            size_t hdr_end = raw.find("\r\n\r\n");
            size_t total_header_len = hdr_end + 4;              // +4 是 "\r\n\r\n" 本身的长度
            std::string cl_str = req.header("content-length");
            size_t content_length = cl_str.empty() ? 0 : std::stoul(cl_str);
            size_t total_request_len = total_header_len + content_length;

            // ----- 阶段 3：确保请求体完整接收 -----
            // 对于 POST 请求，Content-Length 指定了请求体的字节数
            // 可能需要多次读取才能收齐
            while (raw.size() < total_request_len) {
                ssize_t n = co_await AsyncRead(client_fd, buf, sizeof(buf) - 1);
                if (n <= 0) {
                    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                        continue;
                    goto cleanup;
                }
                raw.append(buf, n);
            }

            // ----- 阶段 4：处理管道化（Pipelining）-----
            // 如果读到的数据超过当前请求长度，多余部分属于下一个请求
            if (raw.size() > total_request_len) {
                leftover = raw.substr(total_request_len);
                raw.resize(total_request_len);
            }

            // 用完整数据重新解析（此时 body 已包含在 raw 中）
            req = HttpRequest{};
            if (!req.parse(raw)) goto cleanup;

            // ========== WebSocket 升级检测 ==========
            // 浏览器通过发送带 "Upgrade: websocket" 头的 HTTP 请求来请求协议升级
            std::string upgrade_header = req.header("upgrade");
            auto ws_match = router.match(req.method, req.path);
            if (upgrade_header == "websocket" && ws_match.found && ws_match.handler_name == "websocket") {
                // 提取 WebSocket 握手所需的密钥
                std::string ws_key = req.header("sec-websocket-key");
                std::string accept_key = ws_crypto::websocket_accept_key(ws_key);
                std::string token = req.params.count("token") ? req.params["token"] : "";

                LOG_INFO("WS fd={} upgrade request, token={}...", client_fd, token.substr(0, 8));

                // 通过 Redis 验证 token 对应的用户身份
                auto user_result = co_await AsyncRedisCommand(redis, "GET %s", "token:" + token);
                if (user_result->reply_type != REDIS_REPLY_STRING || user_result->reply_str.empty()) {
                    LOG_WARN("WS fd={} token invalid, reject", client_fd);
                    HttpResponse resp = HttpResponse::error(401, "Unauthorized");
                    std::string data = resp.serialize();
                    size_t off = 0;
                    while (off < data.size()) {
                        ssize_t wn = co_await AsyncWrite(client_fd, data.data() + off, data.size() - off);
                        if (wn <= 0) break;
                        off += wn;
                    }
                    goto cleanup;
                }
                std::string ws_username = user_result->reply_str;
                LOG_INFO("WS fd={} user={} handshake ok", client_fd, ws_username);

                // ----- 发送 WebSocket 101 握手响应 -----
                // 按照 RFC 6455，服务端必须返回 101 状态码和计算好的 Accept 密钥
                std::string handshake =
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " + accept_key + "\r\n"
                    "\r\n";
                {
                    size_t off = 0;
                    while (off < handshake.size()) {
                        ssize_t wn = co_await AsyncWrite(client_fd, handshake.data() + off, handshake.size() - off);
                        if (wn <= 0) goto cleanup;
                        off += wn;
                    }
                }

                // 将此连接注册到全局 WebSocket 管理器（用于后续广播）
                g_ws_manager.add(client_fd, worker, ws_username);

                // ----- 发送历史消息 -----
                // 新用户连接后，从 Redis 拉取最近 50 条消息推送给他
                {
                    auto msgs = co_await AsyncRedisCommand(redis, "LRANGE %s %s %s",
                                                            "chatroom:messages", "-50", "-1");
                    if (msgs->reply_type == REDIS_REPLY_ARRAY && !msgs->reply_str.empty()) {
                        // 消息格式为 "用户名|时间|内容"，用 '|' 分隔
                        std::istringstream iss(msgs->reply_str);
                        std::string line;
                        while (std::getline(iss, line)) {
                            if (line.empty()) continue;
                            size_t p1 = line.find('|');
                            size_t p2 = line.find('|', p1 + 1);
                            if (p1 == std::string::npos || p2 == std::string::npos) continue;
                            std::string u = line.substr(0, p1);
                            std::string t = line.substr(p1+1, p2-p1-1);
                            std::string m = line.substr(p2+1);
                            // 构造 JSON 并通过 WebSocket 帧发送
                            std::string json_msg = "{\"user\":\"" + json_escape(u)
                                + "\",\"time\":\"" + json_escape(t)
                                + "\",\"text\":\"" + json_escape(m) + "\"}";
                            std::string frame = ws_encode_frame(WS_TEXT, json_msg);
                            size_t off = 0;
                            while (off < frame.size()) { // ，逐条编码为 WS 帧发送

                                ssize_t wn = co_await AsyncWrite(client_fd, frame.data() + off, frame.size() - off);
                                if (wn <= 0) goto ws_cleanup;
                                off += wn;
                            }
                        }
                    }
                }

                // ========== WebSocket 消息循环 ==========
                // 握手完成后，连接已从 HTTP 切换为 WebSocket 协议
                // 此循环持续读取客户端发来的 WebSocket 帧，直到连接关闭
                LOG_INFO("WS fd={} entering msg loop", client_fd);
                while (true) {
                    // ----- 读取 WebSocket 帧头（2 字节）-----
                    // 第 1 字节: FIN 位 + opcode（操作码）
                    // 第 2 字节: MASK 位 + payload length（载荷长度）
                    uint8_t header[2];
                    {
                        ssize_t n;
                        int retries = 0;
                        do {
                            n = co_await AsyncRead(client_fd, (char*)header, 2);
                            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                                retries++;
                                LOG_DEBUG("WS fd={} EAGAIN retry #{}", client_fd, retries);
                            }
                        } while (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR));
                        if (n <= 0) {
                            LOG_WARN("WS fd={} read header n={} errno={} retries={}", client_fd, n, errno, retries);
                            break;
                        }
                        // 可能只读到 1 字节（TCP 分片），需要继续读第 2 字节
                        if (n == 1) {
                            ssize_t n2;
                            do {
                                n2 = co_await AsyncRead(client_fd, (char*)header + 1, 1);
                            } while (n2 < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR));
                            if (n2 <= 0) break;
                        }
                    }

                    uint8_t opcode = header[0] & 0x0F;             // 低 4 位是操作码
                    bool masked = (header[1] & 0x80) != 0;         // 最高位标识是否有掩码
                    uint64_t payload_len = header[1] & 0x7F;       // 低 7 位是载荷长度（或长度类型标记）

                    // ----- 扩展长度字段处理 -----
                    // WebSocket 帧的载荷长度编码：
                    //   0-125:   直接使用 7 位值
                    //   126:     后续 2 字节为实际长度（uint16_t，大端序）
                    //   127:     后续 8 字节为实际长度（uint64_t，大端序）
                    if (payload_len == 126) {
                        uint8_t ext[2];
                        ssize_t n = co_await AsyncRead(client_fd, (char*)ext, 2);
                        if (n <= 0) break;
                        payload_len = ((uint64_t)ext[0] << 8) | ext[1];
                    } else if (payload_len == 127) {
                        uint8_t ext[8];
                        ssize_t n = co_await AsyncRead(client_fd, (char*)ext, 8);
                        if (n <= 0) break;
                        payload_len = 0;
                        for (int i = 0; i < 8; i++)
                            payload_len = (payload_len << 8) | ext[i];
                    }

                    // ----- 读取掩码密钥 -----
                    // RFC 6455 规定客户端发送的帧必须使用掩码（4 字节密钥）
                    uint8_t mask_key[4] = {};
                    if (masked) {
                        ssize_t n = co_await AsyncRead(client_fd, (char*)mask_key, 4);
                        if (n <= 0) break;
                    }

                    // ----- 读取载荷数据 -----
                    std::string payload(payload_len, '\0');
                    size_t read_off = 0;
                    while (read_off < payload_len) {
                        ssize_t n = co_await AsyncRead(client_fd, &payload[read_off], payload_len - read_off);
                        if (n <= 0) goto ws_cleanup;
                        read_off += n;
                    }

                    // ----- 解除掩码 -----
                    // 掩码算法：payload[i] XOR mask_key[i % 4]
                    if (masked) {
                        for (size_t i = 0; i < payload.size(); i++)
                            payload[i] ^= mask_key[i % 4];
                    }

                    // ----- 处理不同类型的帧 -----
                    if (opcode == WS_CLOSE) break;      // 关闭帧：结束消息循环

                    if (opcode == WS_PING) {
                        // Ping 帧：必须回复 Pong 帧（载荷原样返回）
                        std::string pong = ws_encode_frame(WS_PONG, payload);
                        size_t off = 0;
                        while (off < pong.size()) {
                            ssize_t wn = co_await AsyncWrite(client_fd, pong.data() + off, pong.size() - off);
                            if (wn <= 0) goto ws_cleanup;
                            off += wn;
                        }
                        continue;
                    }
                    /*
                       WS_TEXT  (0x1) → 处理聊天消息：
                        → 当前时间 + 用户名 + 消息 → Redis RPUSH 存储
                        → LTRIM 保留最近 200 条
                        → 构造 JSON → g_ws_manager.broadcast() 广播给所有人
                    
                    */
                    if (opcode == WS_TEXT && !payload.empty()) {
                        // 文本帧：客户端发来的聊天消息
                        std::string time_str = current_time_str();

                        // 尝试解析 JSON（文件/图片消息）
                        std::string msg_type = "text";
                        std::string msg_url;
                        std::string msg_name;
                        std::string msg_text = payload;

                        // 简单检测是否是 JSON（以 { 开头）
                        if (!payload.empty() && payload[0] == '{') {
                            std::string type_val = extract_json_string(payload, "type");
                            if (!type_val.empty()) {
                                msg_type = type_val;
                                msg_url = extract_json_string(payload, "url");
                                msg_name = extract_json_string(payload, "name");
                                msg_text = "";  // 文件消息没有文本
                            }
                        }

                        // 消息持久化格式："用户名|时间|类型|内容|url|name"
                        std::string entry = ws_username + "|" + time_str + "|" + msg_type + "|" + msg_text + "|" + msg_url + "|" + msg_name;

                        // 存入 Redis list，保留最近 200 条
                        co_await AsyncRedisCommand(redis, "RPUSH %s %s", "chatroom:messages", entry);
                        co_await AsyncRedisCommand(redis, "LTRIM %s %s %s", "chatroom:messages", "-200", "-1");

                        // 构造 JSON 并广播给所有在线的 WebSocket 客户端
                        std::string json_msg = "{\"user\":\"" + json_escape(ws_username)
                            + "\",\"time\":\"" + json_escape(time_str)
                            + "\",\"type\":\"" + json_escape(msg_type) + "\"";
                        if (msg_type == "text") {
                            json_msg += ",\"text\":\"" + json_escape(msg_text) + "\"";
                        } else {
                            json_msg += ",\"url\":\"" + json_escape(msg_url) + "\"";
                            if (!msg_name.empty()) {
                                json_msg += ",\"name\":\"" + json_escape(msg_name) + "\"";
                            }
                        }
                        json_msg += "}";
                        g_ws_manager.broadcast(json_msg);
                    }
                }

            ws_cleanup:
                LOG_INFO("WS fd={} user={} disconnected", client_fd, ws_username);
                g_ws_manager.remove(client_fd);
                goto cleanup;   // WebSocket 连接结束后直接关闭 TCP
            }

            // ========== HTTP Keep-Alive 判断 ==========
            // HTTP/1.1 默认 Keep-Alive，除非显式带 "Connection: close"
            // HTTP/1.0 默认关闭，除非显式带 "Connection: keep-alive"
            std::string conn_header = req.header("connection");
            bool keep_alive = false;
            if (req.version == "HTTP/1.1") {
                keep_alive = (conn_header.find("close") == std::string::npos);
            } else {
                keep_alive = (conn_header.find("keep-alive") != std::string::npos ||
                              conn_header.find("Keep-Alive") != std::string::npos);
            }

            // ========== 路由分发（动态路由） ==========
            HttpResponse resp;

            // 匹配路由
            auto match = router.match(req.method, req.path);

            if (!match.found) {
                resp = HttpResponse::error(404, "Not Found");
            }
            else if (match.handler_name == "index") {
                // GET / → 返回首页
                resp = serve_static("/index.html");
            }
            else if (match.handler_name == "static_css" || match.handler_name == "static_js") {
                // GET /style.css, /app.js → 静态资源
                resp = serve_static(req.path);
            }
            else if (match.handler_name == "register") {
                // POST /api/register → 用户注册
                std::string username = req.json_get("username");
                std::string password = req.json_get("password");

                if (username.empty() || password.empty()) {
                    resp = HttpResponse::error(400, "用户名和密码不能为空");
                } else {
                    std::string pwd_hash = hash_password(password);
                    std::string esc_user = mysql_escape(username);
                    std::string esc_pwd = mysql_escape(pwd_hash);

                    auto insert = co_await AsyncMySQLQuery(
                        worker, thread_pool, mysql_pool,
                        "INSERT IGNORE INTO users(username, password_hash) VALUES('"
                        + esc_user + "', '" + esc_pwd + "')");

                    if (!insert.success) {
                        resp = HttpResponse::error(500, "注册失败: " + insert.error);
                    } else if (insert.affected_rows == 0) {
                        resp = HttpResponse::json("{\"error\":\"用户名已存在\"}");
                        resp.status = 409;
                        resp.status_text = "Conflict";
                    } else {
                        resp = HttpResponse::json("{\"message\":\"注册成功\"}");
                    }
                }
            }
            else if (match.handler_name == "login") {
                // POST /api/login → 用户登录
                std::string username = req.json_get("username");
                std::string password = req.json_get("password");

                if (username.empty() || password.empty()) {
                    resp = HttpResponse::error(400, "用户名和密码不能为空");
                } else {
                    std::string pwd_hash = hash_password(password);
                    std::string esc_user = mysql_escape(username);
                    std::string esc_pwd = mysql_escape(pwd_hash);

                    auto result = co_await AsyncMySQLQuery(
                        worker, thread_pool, mysql_pool,
                        "SELECT id FROM users WHERE username='" + esc_user
                        + "' AND password_hash='" + esc_pwd + "' LIMIT 1");

                    if (result.success && !result.rows.empty()) {
                        std::string tok = generate_token();
                        co_await AsyncRedisCommand(redis, "SET %s %s", "token:" + tok, username);
                        co_await AsyncRedisCommand(redis, "EXPIRE %s %s", "token:" + tok, "3600");
                        resp = HttpResponse::json("{\"token\":\"" + tok + "\",\"message\":\"登录成功\"}");
                    } else {
                        resp = HttpResponse::error(401, "用户名或密码错误");
                    }
                }
            }
            else if (match.handler_name == "get_messages") {
                // POST /api/messages → 获取历史消息
                std::string tok = req.json_get("token");

                if (tok.empty()) {
                    resp = HttpResponse::error(401, "未登录");
                } else {
                    auto user_result = co_await AsyncRedisCommand(redis, "GET %s", "token:" + tok);
                    if (user_result->reply_type != REDIS_REPLY_STRING || user_result->reply_str.empty()) {
                        resp = HttpResponse::error(401, "未登录或登录已过期");
                    } else {
                        auto msgs = co_await AsyncRedisCommand(redis, "LRANGE %s %s %s",
                                                                "chatroom:messages", "-100", "-1");
                        std::string json = "{\"messages\":[";
                        if (msgs->reply_type == REDIS_REPLY_ARRAY && !msgs->reply_str.empty()) {
                            std::istringstream iss(msgs->reply_str);
                            std::string line;
                            bool first = true;
                            while (std::getline(iss, line)) {
                                if (line.empty()) continue;
                                // 新格式: "用户名|时间|类型|文本|url|name"
                                std::vector<std::string> parts;
                                std::istringstream line_ss(line);
                                std::string part;
                                while (std::getline(line_ss, part, '|')) {
                                    parts.push_back(part);
                                }
                                if (parts.size() < 3) continue;  // 兼容旧格式

                                std::string user = parts[0];
                                std::string time = parts[1];
                                std::string type = parts[2];
                                std::string text = parts.size() > 3 ? parts[3] : "";
                                std::string url = parts.size() > 4 ? parts[4] : "";
                                std::string name = parts.size() > 5 ? parts[5] : "";

                                if (!first) json += ",";
                                first = false;
                                json += "{\"user\":\"" + json_escape(user)
                                      + "\",\"time\":\"" + json_escape(time)
                                      + "\",\"type\":\"" + json_escape(type) + "\"";
                                if (type == "text") {
                                    json += ",\"text\":\"" + json_escape(text) + "\"";
                                } else {
                                    json += ",\"url\":\"" + json_escape(url) + "\"";
                                    if (!name.empty()) {
                                        json += ",\"name\":\"" + json_escape(name) + "\"";
                                    }
                                }
                                json += "}";
                            }
                        }
                        json += "]}";
                        resp = HttpResponse::json(json);
                    }
                }
            }
            else if (match.handler_name == "send_message") {
                // POST /api/send → 发送消息
                std::string tok = req.json_get("token");
                std::string message = req.json_get("message");

                if (tok.empty() || message.empty()) {
                    resp = HttpResponse::error(400, "缺少参数");
                } else {
                    auto user_result = co_await AsyncRedisCommand(redis, "GET %s", "token:" + tok);
                    if (user_result->reply_type != REDIS_REPLY_STRING || user_result->reply_str.empty()) {
                        resp = HttpResponse::error(401, "未登录或登录已过期");
                    } else {
                        std::string username = user_result->reply_str;
                        std::string time_str = current_time_str();
                        std::string entry = username + "|" + time_str + "|" + message;
                        co_await AsyncRedisCommand(redis, "RPUSH %s %s", "chatroom:messages", entry);
                        co_await AsyncRedisCommand(redis, "LTRIM %s %s %s", "chatroom:messages", "-200", "-1");
                        resp = HttpResponse::json("{\"message\":\"ok\"}");
                    }
                }
            }
            else if (match.handler_name == "upload") {
                // POST /api/upload → 上传文件
                // 验证 token
                std::string tok = req.json_get("token");

                // multipart/form-data 的 token 在 URL 参数中
                if (tok.empty()) {
                    tok = req.params.count("token") ? req.params["token"] : "";
                }

                if (tok.empty()) {
                    resp = HttpResponse::error(401, "未登录");
                } else {
                    auto user_result = co_await AsyncRedisCommand(redis, "GET %s", "token:" + tok);
                    if (user_result->reply_type != REDIS_REPLY_STRING || user_result->reply_str.empty()) {
                        resp = HttpResponse::error(401, "未登录或登录已过期");
                    } else {
                        // 解析 multipart/form-data
                        std::string content_type = req.header("content-type");
                        std::string boundary = extract_boundary(content_type);

                        if (boundary.empty()) {
                            resp = HttpResponse::error(400, "无效的请求格式");
                        } else {
                            auto files = parse_multipart(req.body, boundary);
                            if (files.empty()) {
                                resp = HttpResponse::error(400, "没有文件");
                            } else {
                                const auto& file = files[0];

                                // 文件大小限制 (10MB)
                                if (file.data.size() > 10 * 1024 * 1024) {
                                    resp = HttpResponse::error(400, "文件过大，最大 10MB");
                                } else {
                                    // 生成 UUID 文件名，保留原扩展名
                                    std::string ext = get_file_extension(file.filename);
                                    std::string new_filename = generate_uuid() + ext;
                                    std::string save_path = "uploads/" + new_filename;

                                    // 保存文件
                                    std::ofstream out(save_path, std::ios::binary);
                                    if (!out.is_open()) {
                                        resp = HttpResponse::error(500, "保存文件失败");
                                    } else {
                                        out.write(file.data.data(), file.data.size());
                                        out.close();

                                        // 返回文件 URL
                                        std::string url = "/uploads/" + new_filename;
                                        resp = HttpResponse::json(
                                            "{\"url\":\"" + json_escape(url)
                                            + "\",\"name\":\"" + json_escape(file.filename)
                                            + "\",\"size\":" + std::to_string(file.data.size()) + "}");

                                        LOG_INFO("File uploaded: {} -> {} ({} bytes)",
                                                 file.filename, new_filename, file.data.size());
                                    }
                                }
                            }
                        }
                    }
                }
            }
            else if (match.handler_name == "uploaded_file") {
                // GET /uploads/* → 返回上传的文件
                // 提取文件名（去掉 /uploads/ 前缀）
                std::string filename = match.remaining_path;

                // 安全检查：防止路径遍历攻击
                if (filename.find("..") != std::string::npos ||
                    filename.find('/') != std::string::npos) {
                    resp = HttpResponse::error(403, "Forbidden");
                } else {
                    std::string filepath = "uploads/" + filename;
                    std::ifstream file(filepath, std::ios::binary);
                    if (!file.is_open()) {
                        resp = HttpResponse::error(404, "文件不存在");
                    } else {
                        // 读取文件内容
                        std::ostringstream oss;
                        oss << file.rdbuf();
                        std::string content = oss.str();

                        // 根据扩展名设置 Content-Type
                        std::string ct = "application/octet-stream";
                        std::string ext = get_file_extension(filename);
                        if (ext == ".jpg" || ext == ".jpeg") ct = "image/jpeg";
                        else if (ext == ".png") ct = "image/png";
                        else if (ext == ".gif") ct = "image/gif";
                        else if (ext == ".webp") ct = "image/webp";
                        else if (ext == ".pdf") ct = "application/pdf";

                        resp = HttpResponse::ok(content, ct);

                        // 设置缓存头（上传的文件一般不会变）
                        resp.headers["Cache-Control"] = "public, max-age=86400";
                    }
                }
            }

            // ========== 设置连接管理头 ==========
            if (keep_alive) {
                resp.headers["Connection"] = "keep-alive";
                resp.headers["Keep-Alive"] = "timeout=30, max=1000";
            } else {
                resp.headers["Connection"] = "close";
            }

            // ========== 发送 HTTP 响应 ==========
            std::string response_data = resp.serialize();
            size_t off = 0;
            while (off < response_data.size()) {
                ssize_t wn = co_await AsyncWrite(client_fd,
                                                 response_data.data() + off,
                                                 response_data.size() - off);
                if (wn <= 0) {
                    if (wn < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                        continue;
                    goto cleanup;
                }
                off += (size_t)wn;
            }

            if (!keep_alive) goto cleanup;
        }
    }

// ========== 连接清理 ==========
// 无论是正常关闭还是异常退出，都会执行到这里
cleanup:
    worker->del_client_fd(client_fd);   // 从 epoll 中移除此 fd 的监听
    close(client_fd);                   // 关闭 socket
}
