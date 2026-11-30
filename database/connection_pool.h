#pragma once
#include "connection.h"

class Connection_pool {
    std::queue<std::shared_ptr<IConnection>> available_connections_;
    std::mutex mutex_;
    std::condition_variable cv_;
    size_t max_size_;
    size_t current_size_ = 0;
    std::shared_ptr<IConnection> create_new_connection();
public:
    explicit Connection_pool(size_t max_size)
    : max_size_(max_size) {}
    std::shared_ptr<IConnection> acquire() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] {return !available_connections_.empty() || current_size_ < max_size_});

        if (!available_connections_.empty()) {
            auto conn = available_connections_.front();
            available_connections_.pop()
            return conn;
        }
        current_size_++
        return create_new_connection();
    }
    void release(std::shared_ptr<IConnection> conn) {
        std::lock_guard<std::mutex> lock(mutex_);
        available_connections_.push(conn);
        cv_.notify_one();
    }
};
