// ev_signal_handler.h — thread-safe signal dispatch via pipe trick
//
// How it works:
//   An async-signal-safe signal handler writes the signal number into the
//   write end of a process-global pipe.  The read end is monitored by an
//   EvChannel inside the event loop, which invokes the registered callbacks
//   safely on the loop thread.
//   On Linux, signalfd could replace the pipe for a cleaner integration with
//   epoll; the pipe approach is used here for broader portability.
//
// LIFECYCLE
// ---------
// The first call to add() binds the internal signal pipe's EvChannel to the
// EvEventLoop* passed to that call. That loop must outlive every registration:
// if it exits while callbacks remain registered elsewhere, the channel is torn
// down and signal dispatch stops working process-wide with no runtime error.
#pragma once

#include <functional>

namespace cppev {

class EvEventLoop;

class EvSignalHandler {
public:
    // Registers cb to be called on loop's thread whenever signum is raised.
    // Multiple callbacks may be registered for the same signal; they are
    // invoked in registration order. Thread-safe.
    static void add(EvEventLoop* loop, int signum, std::function<void()> cb);

    // Removes all callbacks registered for signum on loop. Thread-safe.
    // When the last callback for a signal is removed, the disposition is set
    // to SIG_IGN (ignore) rather than SIG_DFL, to avoid accidentally exposing
    // the process to a signal whose default action is termination. Call
    // reset(signum) explicitly if the default disposition is desired.
    static void remove(EvEventLoop* loop, int signum);

    // Ignores signum for the process (equivalent to signal(signum, SIG_IGN)).
    // Commonly used to suppress SIGPIPE on broken connections.
    static void ignore(int signum);

    // Restores the default OS disposition for signum
    // (equivalent to signal(signum, SIG_DFL)).
    // Use this after remove() if you want the default signal behaviour back.
    static void reset(int signum);

    // Detaches the internal signal pipe channel from loop before the loop is
    // destroyed.  Must be called on the loop thread while the loop's poller is
    // still alive (i.e. from EvEventLoop::~EvEventLoop).  After this call
    // signal delivery to the detached loop stops; other loops are unaffected.
    static void detachLoop(EvEventLoop* loop);
};

}  // namespace cppev
