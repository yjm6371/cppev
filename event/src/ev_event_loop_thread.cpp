#include "ev_event_loop_thread.h"

namespace cppev {

EvEventLoopThread::EvEventLoopThread(const InitCallback& cb,
                                     const std::string&  name)
    : cb_(cb)
    , name_(name)
{}

EvEventLoopThread::~EvEventLoopThread() {
    exiting_ = true;
    if (loop_ != nullptr) {
        loop_->quit();
        if (thread_.joinable()) {
            thread_.join();
        }
    }
}

EvEventLoop* EvEventLoopThread::startLoop() {
    thread_ = std::thread([this]() { threadFunc(); });

    std::unique_lock<std::mutex> lock(mutex_);
    // Wait until the worker thread has constructed its EvEventLoop and set
    // loop_ so we can safely return the pointer.
    cond_.wait(lock, [this]() { return loop_ != nullptr; });
    return loop_;
}

void EvEventLoopThread::threadFunc() {
    EvEventLoop loop;

    if (cb_) {
        cb_(&loop);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        loop_ = &loop;
        cond_.notify_one();
    }

    loop.loop();

    // loop.loop() has returned (quit() was called).  Clear the pointer so
    // the destructor does not call quit() on a destroyed object.
    std::lock_guard<std::mutex> lock(mutex_);
    loop_ = nullptr;
}

}  // namespace cppev
