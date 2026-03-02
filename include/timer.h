#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <random>

class Timer {
public:
    Timer() : is_running_(false), timeout_duration_(0) {
        std::random_device rd;
        gen_.seed(rd());
    }

    ~Timer() {
        Stop();
    }

    void Start() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (is_running_) return;

        is_running_ = true;
        SetRandomTimeoutInternal(); 
        start_time_ = std::chrono::steady_clock::now();
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        is_running_ = true;
        SetRandomTimeoutInternal();
        start_time_ = std::chrono::steady_clock::now();
    }

    void Stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        is_running_ = false;
    }

    bool HasTimedOut() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!is_running_) return false;

        auto now = std::chrono::steady_clock::now();
        return (now - start_time_) >= timeout_duration_;
    }

    bool IsRunning() {
        std::lock_guard<std::mutex> lock(mutex_);
        return is_running_;
    }

private:
    void SetRandomTimeoutInternal() {
        std::uniform_int_distribution<> dist(1000, 2000);
        timeout_duration_ = std::chrono::milliseconds(dist(gen_));
    }

    std::chrono::steady_clock::time_point start_time_;
    std::chrono::milliseconds timeout_duration_;
    std::atomic<bool> is_running_;
    std::mutex mutex_;
    std::mt19937 gen_; 
};