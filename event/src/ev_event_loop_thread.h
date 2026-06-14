#pragma once

#include "../include/ev_event_loop.h"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace cppev {

// Owns one std::thread and the EvEventLoop that runs inside it.
//
// This is the recommended way to run an EvEventLoop on a dedicated thread.
// Because EvEventLoop is permanently bound to its construction thread, you
// cannot construct a loop on thread A and call loop() on thread B.
// EvEventLoopThread solves this by constructing the EvEventLoop inside the
// worker thread and handing back the pointer via a condvar handshake, so
// the loop is always constructed and run on the same thread.
//
// Typical usage:
//
//   EvEventLoopThread worker;
//   EvEventLoop* loop = worker.startLoop();  // blocks until loop is ready
//   loop->runInLoop([](){ /* ... */ });       // schedule work from any thread
//   // worker destructor calls loop->quit() and joins the thread
//
class EvEventLoopThread {
public:
    using InitCallback = std::function<void(EvEventLoop*)>;

    explicit EvEventLoopThread(const InitCallback& cb    = InitCallback(),
                               const std::string&  name = "");
    ~EvEventLoopThread();

    EvEventLoopThread(const EvEventLoopThread&)            = delete;
    EvEventLoopThread& operator=(const EvEventLoopThread&) = delete;

    // Spawns the thread and blocks until the loop is ready.
    // Returns the EvEventLoop that lives in the new thread.
    EvEventLoop* startLoop();

private:
    void threadFunc();

    EvEventLoop*            loop_   {nullptr};
    bool                    exiting_{false};
    std::thread             thread_;
    std::mutex              mutex_;
    std::condition_variable cond_;
    InitCallback            cb_;
    std::string             name_;
};

}  // namespace cppev
