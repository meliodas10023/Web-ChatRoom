/**
 * websocket.h - WebSocket 协议实现
 *
 * 提供：
 *   - WebSocket 握手（HTTP Upgrade）
 *   - WebSocket 帧解析/编码（RFC 6455）
 *   - WSManager: 在线连接管理 + 消息广播
 */
#pragma once

#include "coro_net.h"
#include <string>
#include <vector>
#include <map>
#include <set>
#include <mutex>
#include <functional>
#include <cstring>

// ==================== SHA1 + Base64（WebSocket 握手用）====================

namespace ws_crypto {

// 极简 SHA1 实现（仅供 WebSocket 握手使用）
inline void sha1(const uint8_t* data, size_t len, uint8_t hash[20]) {
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE,
             h3 = 0x10325476, h4 = 0xC3D2E1F0;

    size_t new_len = len + 1;
    while (new_len % 64 != 56) new_len++;
    std::vector<uint8_t> msg(new_len + 8, 0);
    memcpy(msg.data(), data, len);
    msg[len] = 0x80;

    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++)
        msg[new_len + i] = (uint8_t)(bits >> (56 - 8 * i));

    for (size_t offset = 0; offset < msg.size(); offset += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)msg[offset + 4*i] << 24) |
                    ((uint32_t)msg[offset + 4*i+1] << 16) |
                    ((uint32_t)msg[offset + 4*i+2] << 8) |
                    ((uint32_t)msg[offset + 4*i+3]);
        for (int i = 16; i < 80; i++) {
            uint32_t t = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16];
            w[i] = (t << 1) | (t >> 31);
        }

        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else              { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t temp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = temp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    uint32_t hh[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; i++) {
        hash[4*i]   = (uint8_t)(hh[i] >> 24);
        hash[4*i+1] = (uint8_t)(hh[i] >> 16);
        hash[4*i+2] = (uint8_t)(hh[i] >> 8);
        hash[4*i+3] = (uint8_t)(hh[i]);
    }
}

inline std::string base64_encode(const uint8_t* data, size_t len) {
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((len + 2) / 3 * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t n = ((uint32_t)data[i]) << 16;
        if (i + 1 < len) n |= ((uint32_t)data[i+1]) << 8;
        if (i + 2 < len) n |= ((uint32_t)data[i+2]);
        result += table[(n >> 18) & 63];
        result += table[(n >> 12) & 63];
        result += (i + 1 < len) ? table[(n >> 6) & 63] : '=';
        result += (i + 2 < len) ? table[n & 63] : '=';
    }
    return result;
}

inline std::string websocket_accept_key(const std::string& client_key) {
    std::string combined = client_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    uint8_t hash[20];
    sha1((const uint8_t*)combined.data(), combined.size(), hash);
    return base64_encode(hash, 20);
}

} // namespace ws_crypto

// ==================== WebSocket 帧 ====================

enum WSOpcode : uint8_t {
    WS_TEXT    = 0x1,
    WS_BINARY  = 0x2,
    WS_CLOSE   = 0x8,
    WS_PING    = 0x9,
    WS_PONG    = 0xA,
};

struct WSFrame {
    bool fin = true;  //  是否是消息的最后一帧
    uint8_t opcode = WS_TEXT; // 操作码
    std::string payload; // 载荷数据
};

// 编码一个 WebSocket 帧（服务器发送，不需要 mask）
inline std::string ws_encode_frame(uint8_t opcode, const std::string& payload) {
    std::string frame;
    frame += (char)(0x80 | opcode);  // FIN + opcode

    if (payload.size() < 126) {
        frame += (char)payload.size();
    } else if (payload.size() <= 65535) {
        frame += (char)126;
        frame += (char)((payload.size() >> 8) & 0xFF);
        frame += (char)(payload.size() & 0xFF);
    } else {
        frame += (char)127;
        for (int i = 7; i >= 0; i--)
            frame += (char)((payload.size() >> (8 * i)) & 0xFF);
    }
    frame += payload;
    return frame;
}

// ==================== WSManager: 在线连接管理 + 广播 ====================

struct WSClient {
    int fd;
    Worker* worker;
    std::string username;
};

class WSManager {
public:
    void add(int fd, Worker* worker, const std::string& username) {
        std::lock_guard<std::mutex> lock(mu_);
        clients_[fd] = {fd, worker, username};
    }

    void remove(int fd) {
        std::lock_guard<std::mutex> lock(mu_);
        clients_.erase(fd);
    }

    // 广播消息给所有在线客户端
    // WebSocket 帧通常 < 1KB，非阻塞 fd 上同步写入基本不会阻塞
    void broadcast(const std::string& message) {
        std::string frame = ws_encode_frame(WS_TEXT, message);
        std::lock_guard<std::mutex> lock(mu_);
        for (auto& [fd, client] : clients_) {
            size_t off = 0;
            while (off < frame.size()) {
                ssize_t n = ::write(fd, frame.data() + off, frame.size() - off);
                if (n <= 0) break;
                off += n;
            }
        }
    }

    int online_count() {
        std::lock_guard<std::mutex> lock(mu_);
        return (int)clients_.size();
    }

private:
    std::map<int, WSClient> clients_;
    std::mutex mu_;
};

// 全局 WebSocket 管理器
inline WSManager g_ws_manager;
