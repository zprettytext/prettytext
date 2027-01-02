#pragma once
#include <thread>
#include <atomic>
#include <functional>
#include <iostream>

class ZwThreadRunner {
public:
    using ThreadFunc = std::function<void(std::atomic<bool>&)>;

    explicit ZwThreadRunner(ThreadFunc func)
        : _stopRequested(false), _thread([this, func]() {
        func(_stopRequested);
            })
    {
    }

    ZwThreadRunner(const ZwThreadRunner&) = delete;
    ZwThreadRunner& operator=(const ZwThreadRunner&) = delete;

    ZwThreadRunner(ZwThreadRunner&& other) noexcept
        : _stopRequested(other._stopRequested.load()), _thread(std::move(other._thread))
    {
    }

    ~ZwThreadRunner() {
        stop();
        join();
    }

    void stop() {
        _stopRequested.store(true);
    }

    void join() {
        if (_thread.joinable()) {
            _thread.join();
        }
    }

    bool isStopRequested() const {
        return _stopRequested.load();
    }

private:
    std::atomic<bool> _stopRequested;
    std::thread _thread;
};
