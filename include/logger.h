/**
 * logger.h - 异步日志系统
 *
 * 架构：
 *   业务线程（生产者）          日志线程（消费者）
 *       │                          │
 *       │ LOG_INFO("xxx")          │
 *       │ → push 到队列（加锁）     │
 *       │ → 立即返回，不阻塞        │ ← 条件变量唤醒
 *       │                          │ → 批量取出
 *       │                          │ → 格式化 → 写文件
 *       │                          │ → 检查文件大小 → 轮转
 *
 * 用法：
 *   Logger::init("logs/server.log", LogLevel::INFO);
 *   LOG_INFO("server started on port {}", 8080);
 *   LOG_ERROR("connection failed: {}", strerror(errno));
 *   Logger::shutdown();
 *
 * 特性：
 *   - 异步写入：日志调用不阻塞业务线程
 *   - 日志级别：DEBUG / INFO / WARN / ERROR，可运行时修改
 *   - 文件轮转：按大小自动轮转，保留最近 N 个文件
 *   - 批量写入：日志线程一次取多条，减少 write 系统调用
 *   - 线程安全：多线程可同时调用 LOG_* 宏
 */
#pragma once

#include <string>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <fstream>
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <vector>
#include <atomic>
#include <filesystem>

// ==================== 日志级别 ====================

enum class LogLevel {
    DEBUG = 0,
    INFO  = 1,
    WARN  = 2,
    ERROR = 3
};

// 日志级别转字符串
inline const char* log_level_str(LogLevel level) {
    switch (level) {
        case LogLevel::DEBUG: return "DEBUG";
        case LogLevel::INFO:  return "INFO ";
        case LogLevel::WARN:  return "WARN ";
        case LogLevel::ERROR: return "ERROR";
        default: return "?????";
    }
}

// ==================== 日志条目 ====================

struct LogEntry {
    LogLevel    level;
    std::string message;
    std::string timestamp;   // 预格式化的时间戳
};

// ==================== 简单格式化工具 ====================
// 支持 {} 占位符，类似 fmt::format 但更简单

namespace logfmt {

// 基础情况：没有参数，直接返回模板
inline std::string format(const std::string& tpl) {
    return tpl;
}

// 递归展开：用第一个参数替换第一个 {}
template<typename T, typename... Args>
std::string format(const std::string& tpl, const T& first, const Args&... rest) {
    std::ostringstream oss;
    size_t pos = tpl.find("{}");
    if (pos != std::string::npos) {
        oss << tpl.substr(0, pos) << first << tpl.substr(pos + 2);
        return format(oss.str(), rest...);
    }
    return tpl;  // 没有 {} 了，原样返回
}

}  // namespace logfmt

// ==================== 核心：异步日志器 ====================

class Logger {
public:
    // 获取全局单例
    static Logger& instance() {
        static Logger logger;
        return logger;
    }

    /**
     * 初始化日志系统
     * @param log_file  日志文件路径，如 "logs/server.log"
     * @param level     最低日志级别（低于此级别的日志被丢弃）
     * @param max_size  单个日志文件最大大小（字节），默认 50MB
     * @param max_files 保留的轮转文件数量，默认 5
     */
    static void init(const std::string& log_file,
                     LogLevel level = LogLevel::INFO,
                     size_t max_size = 50 * 1024 * 1024,
                     int max_files = 5) {
        instance().init_impl(log_file, level, max_size, max_files);
    }

    // 关闭日志系统（等待队列消费完毕）
    static void shutdown() {
        instance().shutdown_impl();
    }

    // 动态修改日志级别
    static void set_level(LogLevel level) {
        instance().min_level_.store(level, std::memory_order_relaxed);
    }

    // 写入一条日志（业务线程调用，立即返回）
    void log(LogLevel level, const std::string& file, int line, const std::string& msg) {
        // 级别过滤：在加锁之前就判断，避免不必要的开销
        if (level < min_level_.load(std::memory_order_relaxed)) return;

        // 生成时间戳
        auto now = std::chrono::system_clock::now();
        auto time_t = std::chrono::system_clock::to_time_t(now);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()) % 1000;

        std::ostringstream ts;
        // localtime 不是线程安全的，用 localtime_r（POSIX）
        struct tm tm_buf;
        localtime_r(&time_t, &tm_buf);
        ts << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
        ts << "." << std::setfill('0') << std::setw(3) << ms.count();

        // 构造日志条目
        LogEntry entry;
        entry.level = level;
        entry.message = msg;
        entry.timestamp = ts.str();

        // 加锁，推入队列
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // 背压控制：队列过满时丢弃 DEBUG 日志
            if (queue_.size() > max_queue_size_ && level == LogLevel::DEBUG) {
                return;  // 丢弃
            }
            queue_.push(std::move(entry));
        }
        // 唤醒日志线程
        cv_.notify_one();
    }

private:
    Logger() = default;

    ~Logger() {
        shutdown_impl();
    }

    // 禁止拷贝
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    // 初始化实现
    void init_impl(const std::string& log_file, LogLevel level,
                   size_t max_size, int max_files) {
        log_file_ = log_file;
        min_level_.store(level, std::memory_order_relaxed);
        max_file_size_ = max_size;
        max_files_ = max_files;

        // 创建日志目录
        std::filesystem::path path(log_file);
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }

        // 打开日志文件（追加模式）
        file_.open(log_file, std::ios::app);
        if (!file_.is_open()) {
            std::cerr << "[Logger] failed to open " << log_file << std::endl;
            return;
        }

        // 启动日志线程
        running_.store(true, std::memory_order_release);
        worker_thread_ = std::thread(&Logger::worker_loop, this);
    }

    // 关闭实现
    void shutdown_impl() {
        if (!running_.load(std::memory_order_acquire)) return;

        // 通知日志线程退出
        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_.store(false, std::memory_order_release);
        }
        cv_.notify_one();

        // 等待日志线程结束
        if (worker_thread_.joinable()) {
            worker_thread_.join();
        }

        // 刷盘，关闭文件
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
    }

    // 日志线程主循环
    void worker_loop() {
        while (true) {
            // 批量取出日志条目
            std::vector<LogEntry> batch;
            {
                std::unique_lock<std::mutex> lock(mutex_);

                // 队列为空时等待，超时 1 秒也唤醒（定时刷盘）
                cv_.wait_for(lock, std::chrono::seconds(1), [this] {
                    return !queue_.empty() || !running_.load(std::memory_order_relaxed);
                });

                // 取出所有待处理的日志
                while (!queue_.empty()) {
                    batch.push_back(std::move(queue_.front()));
                    queue_.pop();
                }

                // 如果收到停止信号且队列已空，退出
                if (!running_.load(std::memory_order_relaxed) && batch.empty()) {
                    return;
                }
            }

            // 批量写入文件
            write_batch(batch);
        }
    }

    // 批量写入
    void write_batch(const std::vector<LogEntry>& batch) {
        for (const auto& entry : batch) {
            // 格式化日志行：[时间] [级别] 消息
            std::string line = "[" + entry.timestamp + "] ["
                             + log_level_str(entry.level) + "] "
                             + entry.message + "\n";

            // 写文件
            if (file_.is_open()) {
                file_ << line;
                current_size_ += line.size();
            }

            // ERROR 级别同时输出到 stderr
            if (entry.level >= LogLevel::ERROR) {
                std::cerr << line;
            }
        }

        // 刷盘
        if (file_.is_open()) {
            file_.flush();
        }

        // 检查是否需要轮转
        if (current_size_ >= max_file_size_) {
            rotate();
        }
    }

    // 文件轮转
    void rotate() {
        if (!file_.is_open()) return;

        file_.flush();
        file_.close();

        // server.log.5 → 删除（超过保留数量）
        // server.log.4 → server.log.5
        // server.log.3 → server.log.4
        // ...
        // server.log   → server.log.1
        for (int i = max_files_ - 1; i >= 1; i--) {
            std::string old_name = log_file_ + "." + std::to_string(i);
            std::string new_name = log_file_ + "." + std::to_string(i + 1);
            if (std::filesystem::exists(old_name)) {
                if (i == max_files_ - 1) {
                    std::filesystem::remove(old_name);  // 删除最老的
                } else {
                    std::filesystem::rename(old_name, new_name);
                }
            }
        }

        // 当前文件 → server.log.1
        std::filesystem::rename(log_file_, log_file_ + ".1");

        // 重新打开新文件
        file_.open(log_file_, std::ios::app);
        current_size_ = 0;
    }

    // ---- 成员变量 ----
    std::string   log_file_;                    // 日志文件路径
    std::ofstream file_;                        // 文件流
    size_t        max_file_size_ = 50 * 1024 * 1024;  // 单文件最大 50MB
    int           max_files_ = 5;               // 保留 5 个轮转文件
    size_t        current_size_ = 0;            // 当前文件已写入大小

    std::queue<LogEntry>   queue_;              // 日志队列
    std::mutex             mutex_;              // 保护队列的互斥锁
    std::condition_variable cv_;                // 唤醒日志线程的条件变量
    size_t        max_queue_size_ = 100000;     // 队列最大长度（背压控制）

    std::thread            worker_thread_;      // 日志线程
    std::atomic<bool>      running_{false};     // 运行标志
    std::atomic<LogLevel>  min_level_{LogLevel::INFO};  // 最低日志级别
};

// ==================== 便捷宏 ====================
// 自动捕获文件名和行号，支持 {} 格式化
//
// 用法：
//   LOG_INFO("server started on port {}", 8080);
//   LOG_ERROR("mysql query failed: {}", error_msg);

#define LOG_DEBUG(...) \
    Logger::instance().log(LogLevel::DEBUG, __FILE__, __LINE__, \
        logfmt::format(__VA_ARGS__))

#define LOG_INFO(...) \
    Logger::instance().log(LogLevel::INFO, __FILE__, __LINE__, \
        logfmt::format(__VA_ARGS__))

#define LOG_WARN(...) \
    Logger::instance().log(LogLevel::WARN, __FILE__, __LINE__, \
        logfmt::format(__VA_ARGS__))

#define LOG_ERROR(...) \
    Logger::instance().log(LogLevel::ERROR, __FILE__, __LINE__, \
        logfmt::format(__VA_ARGS__))
