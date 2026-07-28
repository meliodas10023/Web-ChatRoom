/**
 * async_mysql.h - 协程异步 MySQL 访问
 *
 * 线程池 + MySQL 连接池，协程以 co_await 方式异步等待 SQL 执行结果。
 * 连接不够时协程挂起（不阻塞 worker 线程），连接归还时自动恢复。
 *
 * 提供：
 *   - MySQLPool:        MySQL 连接池（内部使用 mutex，在线程池中阻塞等待）
 *   - ThreadPool:       通用线程池
 *   - MySQLResult:      查询结果
 *   - AsyncMySQLQuery:  co_await 异步 MySQL 查询
 *   - AsyncMySQLExec:   co_await 异步 MySQL 执行（INSERT/UPDATE/DELETE）
 */
#pragma once

#include "coro_net.h"
#include "logger.h"
#include <mysql/mysql.h>
#include <functional>
#include <future>
#include <condition_variable>

// ==================== 线程池 ====================

class ThreadPool {
public:
    ThreadPool(int num_threads) : stop_(false) {
        for (int i = 0; i < num_threads; ++i) {
            workers_.emplace_back([this] {
                while (true) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lock(mutex_);
                        cv_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
                        if (stop_ && tasks_.empty()) return;
                        task = std::move(tasks_.front());
                        tasks_.pop();
                    }
                    task();
                }
            });
        }
    }

    ~ThreadPool() {
        { std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
        cv_.notify_all();
        for (auto& t : workers_) t.join();
    }

    void submit(std::function<void()> task) {
        { std::lock_guard<std::mutex> lock(mutex_); tasks_.push(std::move(task)); }
        cv_.notify_one();
    }

private:
    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_;
};

// ==================== MySQL 连接池 ====================

class MySQLPool {
public:
    MySQLPool(const std::string& host, int port,
              const std::string& user, const std::string& password,
              const std::string& db, int pool_size)
        : host_(host), port_(port), user_(user), password_(password),
          db_(db), pool_size_(pool_size)
    {
        for (int i = 0; i < pool_size_; ++i) {
            MYSQL* conn = create_connection();
            if (conn) pool_.push(conn);
        }
        std::cout << "[MySQLPool] Created " << pool_.size() << " connections" << std::endl;
    }

    ~MySQLPool() {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!pool_.empty()) {
            mysql_close(pool_.front());
            pool_.pop();
        }
    }

    MYSQL* acquire() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (pool_.empty()) {
            cv_.wait(lock);
        }
        MYSQL* conn = pool_.front();
        pool_.pop();

        if (mysql_ping(conn) != 0) { // 为0连接正常，可直接拿去执行 SQL；非0说明链接断了，关闭原链接，重新创造
            mysql_close(conn);
            conn = create_connection();
        }
        return conn;
    }

    void release(MYSQL* conn) {
        if (!conn) return;
        std::lock_guard<std::mutex> lock(mutex_);
        pool_.push(conn);
        cv_.notify_one();
    }

private:
    MYSQL* create_connection() {
        MYSQL* conn = mysql_init(nullptr);
        if (!conn) return nullptr;

        unsigned int timeout = 5;
        mysql_options(conn, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");

        if (!mysql_real_connect(conn, host_.c_str(), user_.c_str(),
                                password_.c_str(), db_.c_str(), port_,
                                nullptr, 0)) {
            LOG_ERROR("MySQLPool connect failed: {}", mysql_error(conn));
            mysql_close(conn);
            return nullptr;
        }
        return conn;
    }

    std::string host_;
    int port_;
    std::string user_, password_, db_;
    int pool_size_;
    std::queue<MYSQL*> pool_;
    std::mutex mutex_;
    std::condition_variable cv_;
};

// ==================== MySQL 查询结果 ====================

struct MySQLResult {
    bool success = false;
    std::string error;
    std::vector<std::vector<std::string>> rows;
    uint64_t affected_rows = 0;
    uint64_t insert_id = 0;
};

// ==================== AsyncMySQLQuery ====================

class AsyncMySQLQuery {
public:
    AsyncMySQLQuery(Worker* worker, ThreadPool* tp, MySQLPool* pool,
                    const std::string& sql)
        : worker_(worker), tp_(tp), pool_(pool), sql_(sql) {}

    bool await_ready() { return false; }

    void await_suspend(std::coroutine_handle<> h) {
        handle_ = h;
        tp_->submit([this]() {
            MYSQL* conn = pool_->acquire();
            if (!conn) {
                result_.success = false;
                result_.error = "Failed to acquire MySQL connection";
                worker_->schedule(handle_);
                return;
            }

            if (mysql_real_query(conn, sql_.c_str(), sql_.size()) != 0) {
                result_.success = false;
                result_.error = mysql_error(conn);
                pool_->release(conn);
                worker_->schedule(handle_);
                return;
            }

            MYSQL_RES* res = mysql_store_result(conn);
            if (res) {
                int num_fields = mysql_num_fields(res);
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res))) {
                    unsigned long* lengths = mysql_fetch_lengths(res);
                    std::vector<std::string> r;
                    r.reserve(num_fields);
                    for (int i = 0; i < num_fields; ++i) {
                        r.emplace_back(row[i] ? std::string(row[i], lengths[i]) : "");
                    }
                    result_.rows.push_back(std::move(r));
                }
                mysql_free_result(res);
                result_.success = true;
            } else {
                if (mysql_field_count(conn) == 0) {
                    result_.affected_rows = mysql_affected_rows(conn);
                    result_.insert_id = mysql_insert_id(conn);
                    result_.success = true;
                } else {
                    result_.success = false;
                    result_.error = mysql_error(conn);
                }
            }

            pool_->release(conn);
            worker_->schedule(handle_);
        });
    }

    MySQLResult await_resume() {
        return std::move(result_);
    }

private:
    Worker* worker_;
    ThreadPool* tp_;
    MySQLPool* pool_;
    std::string sql_;
    MySQLResult result_;
    std::coroutine_handle<> handle_;
};

// 辅助：对 SQL 中的特殊字符进行转义（防 SQL 注入）
inline std::string mysql_escape(const std::string& s) {
    std::string result;
    result.reserve(s.size() * 2);
    for (char c : s) {
        switch (c) {
            case '\'': result += "\\'"; break;
            case '"':  result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\0': result += "\\0"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\x1a': result += "\\Z"; break;
            default: result += c;
        }
    }
    return result;
}
