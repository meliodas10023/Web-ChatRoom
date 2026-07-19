/**
 * async_redis.h - 协程异步 Redis 访问
 *
 * 基于 hiredis-async，每个 Worker 一个异步连接，所有协程共享。
 * 提供：
 *   - RedisAwaiter:       Redis 命令结果
 *   - AsyncRedisCommand:  co_await 异步 Redis 命令
 *   - WorkerRedis:        Worker 级 Redis 连接管理（含 hiredis-async 适配器）
 */
#pragma once

#include "coro_net.h"
#include <hiredis/hiredis.h>
#include <hiredis/async.h>

// ==================== RedisAwaiter ====================

struct RedisAwaiter {
    std::coroutine_handle<> handle;
    int reply_type = 0;
    std::string reply_str;
    long long reply_integer = 0;
    bool completed = false;
};

// ==================== WorkerRedis ====================

class WorkerRedis {
public:
    WorkerRedis(Worker* worker, const std::string& host, int port)
        : worker_(worker)
    {
        ctx_ = redisAsyncConnect(host.c_str(), port);
        if (!ctx_ || ctx_->err) {
            std::cerr << "Worker " << worker->id() << " Redis connect failed: "
                      << (ctx_ ? ctx_->errstr : "null") << std::endl;
            ctx_ = nullptr;
            return;
        }

        ctx_->data = this;

        ctx_->ev.data = this;
        ctx_->ev.addRead  = [](void* p) { auto* s = (WorkerRedis*)p; s->reading_ = true;  s->update_events(); };
        ctx_->ev.delRead  = [](void* p) { auto* s = (WorkerRedis*)p; s->reading_ = false; s->update_events(); };
        ctx_->ev.addWrite = [](void* p) { auto* s = (WorkerRedis*)p; s->writing_ = true;  s->update_events(); };
        ctx_->ev.delWrite = [](void* p) { auto* s = (WorkerRedis*)p; s->writing_ = false; s->update_events(); };
        ctx_->ev.cleanup  = [](void* p) { auto* s = (WorkerRedis*)p; s->cleanup(); };

        fd_ = ctx_->c.fd;

        epoll_event ev{};
        ev.events = 0;
        ev.data.fd = fd_;
        epoll_ctl(worker_->epoll_fd(), EPOLL_CTL_ADD, fd_, &ev);
        in_epoll_ = true;

        worker_->register_fd_handler(fd_, [this](uint32_t events) {
            if (events & EPOLLIN)  redisAsyncHandleRead(ctx_);
            if (events & EPOLLOUT) redisAsyncHandleWrite(ctx_);
        });
    }

    ~WorkerRedis() {
        if (ctx_) {
            worker_->unregister_fd_handler(fd_);
            redisAsyncDisconnect(ctx_);
        }
    }

    redisAsyncContext* ctx() { return ctx_; }
    Worker* worker() { return worker_; }

    static void command_callback(redisAsyncContext* c, void* r, void* privdata) {
        auto* awaiter = (RedisAwaiter*)privdata;
        auto* reply = (redisReply*)r;

        if (reply) {
            awaiter->reply_type = reply->type;
            if (reply->type == REDIS_REPLY_STRING && reply->str)
                awaiter->reply_str = std::string(reply->str, reply->len);
            else if (reply->type == REDIS_REPLY_INTEGER)
                awaiter->reply_integer = reply->integer;
            else if (reply->type == REDIS_REPLY_ARRAY) {
                // 将数组元素用 \n 拼接（简单处理 LRANGE 等命令的返回）
                std::string result;
                for (size_t i = 0; i < reply->elements; ++i) {
                    if (reply->element[i] && reply->element[i]->type == REDIS_REPLY_STRING) {
                        if (!result.empty()) result += "\n";
                        result += std::string(reply->element[i]->str, reply->element[i]->len);
                    }
                }
                awaiter->reply_str = std::move(result);
                awaiter->reply_type = REDIS_REPLY_ARRAY;
            }
        }
        awaiter->completed = true;

        auto* wr = (WorkerRedis*)c->data;
        wr->worker_->add_pending_resume(awaiter->handle);
    }

private:
    void update_events() {
        if (!in_epoll_ || fd_ < 0) return;
        uint32_t events = 0;
        if (reading_) events |= EPOLLIN;
        if (writing_) events |= EPOLLOUT;
        epoll_event ev{};
        ev.events = events;
        ev.data.fd = fd_;
        epoll_ctl(worker_->epoll_fd(), EPOLL_CTL_MOD, fd_, &ev);
    }

    void cleanup() {
        if (in_epoll_ && fd_ >= 0) {
            epoll_ctl(worker_->epoll_fd(), EPOLL_CTL_DEL, fd_, nullptr);
            in_epoll_ = false;
        }
    }

    Worker* worker_;
    redisAsyncContext* ctx_ = nullptr;
    int fd_ = -1;
    bool reading_ = false;
    bool writing_ = false;
    bool in_epoll_ = false;
};

// ==================== AsyncRedisCommand ====================

class AsyncRedisCommand {
public:
    // 无参命令
    AsyncRedisCommand(WorkerRedis* wr, const char* cmd)
        : wr_(wr), cmd_(cmd) {
        awaiter_ = std::make_shared<RedisAwaiter>();
    }

    // 1 参命令
    AsyncRedisCommand(WorkerRedis* wr, const char* fmt, const std::string& a1)
        : wr_(wr), fmt_(fmt), a1_(a1) {
        awaiter_ = std::make_shared<RedisAwaiter>();
    }

    // 2 参命令
    AsyncRedisCommand(WorkerRedis* wr, const char* fmt,
                      const std::string& a1, const std::string& a2)
        : wr_(wr), fmt_(fmt), a1_(a1), a2_(a2) {
        awaiter_ = std::make_shared<RedisAwaiter>();
    }

    // 3 参命令
    AsyncRedisCommand(WorkerRedis* wr, const char* fmt,
                      const std::string& a1, const std::string& a2,
                      const std::string& a3)
        : wr_(wr), fmt_(fmt), a1_(a1), a2_(a2), a3_(a3) {
        awaiter_ = std::make_shared<RedisAwaiter>();
    }

    bool await_ready() { return false; }

    void await_suspend(std::coroutine_handle<> h) {
        awaiter_->handle = h;
        int rc = REDIS_ERR;

        if (!fmt_) {
            rc = redisAsyncCommand(wr_->ctx(), WorkerRedis::command_callback,
                                   awaiter_.get(), cmd_);
        } else if (a2_.empty() && a3_.empty()) {
            rc = redisAsyncCommand(wr_->ctx(), WorkerRedis::command_callback,
                                   awaiter_.get(), fmt_, a1_.c_str());
        } else if (a3_.empty()) {
            rc = redisAsyncCommand(wr_->ctx(), WorkerRedis::command_callback,
                                   awaiter_.get(), fmt_, a1_.c_str(), a2_.c_str());
        } else {
            rc = redisAsyncCommand(wr_->ctx(), WorkerRedis::command_callback,
                                   awaiter_.get(), fmt_, a1_.c_str(), a2_.c_str(), a3_.c_str());
        }

        if (rc != REDIS_OK) {
            awaiter_->reply_type = REDIS_REPLY_ERROR;
            awaiter_->reply_str = "redisAsyncCommand failed";
            awaiter_->completed = true;
            wr_->worker()->add_pending_resume(h);
        }
    }

    std::shared_ptr<RedisAwaiter> await_resume() {
        return awaiter_;
    }

private:
    WorkerRedis* wr_;
    const char* cmd_ = nullptr;
    const char* fmt_ = nullptr;
    std::string a1_, a2_, a3_;
    std::shared_ptr<RedisAwaiter> awaiter_;
};
