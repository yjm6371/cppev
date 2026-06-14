// ev_event_loop_pool.h — thread pool of event loops (one loop per thread)
//
// LIFETIME CONSTRAINT: EvEventLoopPool must be destroyed after the base loop
// has exited (i.e. after loop() returns), or from within the base loop thread
// via baseLoop->runInLoop(). Destroying the pool while the base loop is still
// dispatching callbacks that reference worker loops is a use-after-free.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cppev {

class EvEventLoop;

class EvEventLoopPool {
public:
    using InitCallback = std::function<void(EvEventLoop*)>;

    // baseLoop: the event loop running in the main thread (e.g. the acceptor loop).
    explicit EvEventLoopPool(EvEventLoop* baseLoop,
                             const std::string& name = "cppev");
    ~EvEventLoopPool();

    EvEventLoopPool(const EvEventLoopPool&)            = delete;
    EvEventLoopPool& operator=(const EvEventLoopPool&) = delete;

    // -- Configuration (must be called before start()) --------------------------

    // Sets the number of worker threads. 0 means single-threaded (baseLoop only).
    void setThreadNum(int num);

    // -- Startup ----------------------------------------------------------------

    // Spawns the worker threads. initCb is called inside each new thread
    // after its EvEventLoop has been constructed.
    // Call in base loop thread only.
    void start(InitCallback initCb = InitCallback());

    // -- Loop selection ---------------------------------------------------------

    // Returns the next available loop using round-robin. Call in loop thread only.
    EvEventLoop* getNextLoop();

    // Maps hashCode to a fixed loop so the same connection always stays on the
    // same thread. Call in loop thread only.
    EvEventLoop* getLoopForHash(size_t hashCode);

    // Returns all loops including baseLoop (useful for broadcasting tasks).
    // Call in loop thread only.
    std::vector<EvEventLoop*> getAllLoops();

    // -- State queries ----------------------------------------------------------
    bool               started()   const;
    int                threadNum() const;
    const std::string& name()      const;

private:
    // PIMPL: baseLoop_, threads_, loops_, next_, started_, threadNum_, name_
    // are all hidden in Impl (defined in ev_event_loop_pool.cpp).
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cppev
