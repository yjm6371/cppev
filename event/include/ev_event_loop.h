// ev_event_loop.h — core event loop, at most one instance per thread
#pragma once

#include "ev_timestamp.h"
#include "ev_timer_id.h"

#include <functional>
#include <memory>

namespace cppev {

class EvChannel;

// THREAD CONSTRAINT
// -----------------
// An EvEventLoop is permanently bound to the thread that constructs it.
// The constructor captures the calling thread's ID via pthread_self().
// Every operation that touches the poller or any EvChannel
// (enableReading, disableAll, remove, etc.) asserts that it runs on that
// same thread.  Violating this causes an immediate abort.
//
// Correct usage patterns:
//
//   Pattern A — single-threaded (construct and run on the same thread):
//
//     EvEventLoop loop;          // constructed on thread T
//     EvChannel ch(&loop, fd);
//     ch.setReadCallback(...);
//     ch.enableReading();        // must be called on T
//     loop.loop();               // must be called on T; blocks until quit()
//
//   Pattern B — dedicated worker thread (recommended for multi-threaded use):
//
//     EvEventLoopThread t;
//     EvEventLoop* loop = t.startLoop(); // loop is constructed inside t's thread
//     loop->runInLoop([loop]{ ... });    // schedule work safely from any thread
//
//   Anti-pattern (aborts immediately):
//
//     EvEventLoop loop;                        // constructed on thread A
//     std::thread([&]{ loop.loop(); }).join(); // runs on thread B  ->  ABORT
//
class EvEventLoop {
public:
    using Task = std::function<void()>;

    // Must be constructed on the thread that will later call loop() (see class note).
    EvEventLoop();
    ~EvEventLoop();

    EvEventLoop(const EvEventLoop&)            = delete;
    EvEventLoop& operator=(const EvEventLoop&) = delete;

    // -- Lifecycle ---------------------------------------------------------------

    // Starts the event loop. Blocks until quit() is called.
    // Must be called on the thread that constructed this object (see class note).
    void loop();

    // Signals the loop to exit. Thread-safe.
    void quit();

    // -- Cross-thread task dispatch ----------------------------------------------

    // Runs cb immediately when called from the loop thread; otherwise queues it.
    // Thread-safe.
    void runInLoop(Task cb);

    // Enqueues cb for execution in the next loop iteration. Thread-safe.
    void queueInLoop(Task cb);

    // -- Timers ------------------------------------------------------------------

    // Fires cb once at the given absolute timestamp. Thread-safe.
    EvTimerId runAt(EvTimestamp time, Task cb);

    // Fires cb once after delaySeconds seconds. Thread-safe.
    EvTimerId runAfter(double delaySeconds, Task cb);

    // Fires cb repeatedly every intervalSeconds seconds. Thread-safe.
    EvTimerId runEvery(double intervalSeconds, Task cb);

    // Cancels a previously registered timer. No-op for invalid ids. Thread-safe.
    void cancelTimer(EvTimerId id);

    // -- Utilities ---------------------------------------------------------------

    // Returns true when called from the thread that owns this loop.
    bool isInLoopThread() const;

    // Aborts the process if not called from the loop thread.
    void assertInLoopThread() const;

    // Unblocks the loop if it is sleeping in epoll_wait. Thread-safe.
    void wakeup();

    // Returns the EvEventLoop bound to the calling thread, or nullptr.
    static EvEventLoop* currentThreadLoop();

private:
    // Only EvChannel needs to reach into the poller via these methods.
    friend class EvChannel;

    // Called by EvChannel::update() / remove() — loop thread only.
    void updateChannel(EvChannel* channel);
    void removeChannel(EvChannel* channel);
    bool hasChannel(EvChannel* channel) const;

    // Drains the pending task queue. Called at the end of every loop iteration.
    void doPendingTasks();

    // PIMPL: all implementation details (poller, timer queue, wakeup fd,
    // pending tasks, thread id) live in Impl, which is defined in the .cpp.
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cppev
