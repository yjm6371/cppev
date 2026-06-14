// ev_app.h — single-threaded / multi-threaded application entry point
//
// EvApp composes EvEventLoop, EvSignalHandler and the timer API into one
// convenient base class.  Derive from it to build the main application:
//
//   class MyApp : public EvApp {
//   protected:
//       void onStart() override {
//           acc_.listen();
//       }
//       void onStop() override {
//           // cleanup
//       }
//       void handleSignal(int signum) override {
//           if (signum == SIGHUP) { reloadConfig(); }
//           else                  { EvApp::handleSignal(signum); }
//       }
//   private:
//       EvTcpAcceptor acc_{loop(), ...};
//   };
//
//   int main(int argc, char* argv[]) {
//       MyConfig cfg;
//       cfg.parse(argc, argv);
//       MyApp app(cfg);
//       app.run();   // blocks until quit()
//   }
//
// Signal handling
// ---------------
// handleSignal(int signum) is the single virtual entry point for all signals.
// By default, SIGINT, SIGTERM, and SIGHUP are routed to it; the default
// implementation calls quit() for SIGINT/SIGTERM and ignores SIGHUP.
// SIGPIPE is always suppressed at the OS level and never delivered.
// Call watchSignal(signum) (e.g. in onStart()) to route additional signals
// such as SIGUSR1/SIGUSR2 into handleSignal().  Override handleSignal() to
// change handling logic; call EvApp::handleSignal(signum) to delegate signals
// you do not handle yourself back to the default behaviour.
//
// I/O thread pool
// ---------------
// Call setThreadNum(n) before run() to enable a pool of n worker event loops.
// Use nextLoop() to distribute acceptor connections across worker loops.
// When n == 0 (the default), nextLoop() returns the main loop.
//
// Background tasks
// ----------------
// runAsync(task, done) runs task in a detached thread and, when it finishes,
// schedules done() back on the main loop thread.  Use this for short-lived
// blocking or CPU-bound work that should not stall the event loop.
//
// EvApp must be constructed and used on the same thread (it contains an
// EvEventLoop, which inherits that thread-binding constraint).
#pragma once

#include <ev_config.h>

#include <ev_event_loop.h>
#include <ev_event_loop_pool.h>
#include <ev_signal_handler.h>
#include <ev_timer_id.h>
#include <ev_timestamp.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace cppev {
namespace framework {

class EvApp {
public:
    EvApp();

    // Initialises the app from a parsed EvConfig (or subclass).
    // Reads: logLevel, logSink, reusePort, appName.
    explicit EvApp(const EvConfig& cfg);

    virtual ~EvApp();

    EvApp(const EvApp&)            = delete;
    EvApp& operator=(const EvApp&) = delete;

    // -- Main loop --------------------------------------------------------------

    // Starts the event loop. Calls onStart(), blocks until quit(), then onStop().
    void run();

    // Signals the loop to exit. Thread-safe.
    void quit();

    // Returns true while the event loop is running (between onStart and onStop).
    // thread-safe
    bool isRunning() const;

    // -- Application name -------------------------------------------------------

    // Returns the application name (set via EvConfig::appName, or empty string).
    const std::string& name() const;

    // -- Timers -----------------------------------------------------------------

    // Fires cb once after delaySec seconds. Thread-safe.
    EvTimerId runAfter(double delaySec, std::function<void()> cb);

    // Fires cb repeatedly every intervalSec seconds. Thread-safe.
    EvTimerId runEvery(double intervalSec, std::function<void()> cb);

    // Fires cb once at the given absolute timestamp. Thread-safe.
    EvTimerId runAt(EvTimestamp when, std::function<void()> cb);

    // Cancels a previously registered timer. Thread-safe.
    void cancelTimer(EvTimerId id);

    // -- Signals ----------------------------------------------------------------

    // Routes signum into the virtual handleSignal() dispatcher.
    // SIGINT, SIGTERM, and SIGHUP are already watched by default.
    // Call this (e.g. in onStart()) to add more signals such as SIGUSR1/SIGUSR2.
    // Calling watchSignal() for an already-watched signal is a no-op.
    void watchSignal(int signum);

    // Ignores signum at the OS level (SIG_IGN). Useful for SIGPIPE.
    void ignoreSignal(int signum);

    // Stops routing signum into handleSignal() and removes the OS handler.
    void removeSignal(int signum);

    // -- Cross-thread dispatch --------------------------------------------------

    // Runs cb on the main loop thread. If called from the loop thread, executes
    // immediately; otherwise wakes the loop. Thread-safe.
    void runInLoop(std::function<void()> cb);

    // Queues cb to be run at the next loop iteration. Thread-safe.
    void queueInLoop(std::function<void()> cb);

    // -- Background tasks -------------------------------------------------------

    // Runs task in a detached background thread.
    // On completion, schedules done() on the main loop thread (thread-safe).
    // done may be empty if no completion callback is needed.
    void runAsync(std::function<void()> task,
                  std::function<void()> done = std::function<void()>());

    // Overload for tasks that produce a result of type T.
    // task() is executed in a background thread; its return value is passed
    // directly to done(result) on the main loop thread.  No shared_ptr needed.
    //
    // Example:
    //   app.runAsync<std::string>(
    //       []()                        { return readFile("/etc/cfg"); },
    //       [](const std::string& data) { applyConfig(data); }
    //   );
    template<typename T>
    void runAsync(std::function<T()>            task,
                  std::function<void(const T&)> done) {
        std::thread([this, task, done]() {
            T result = task();
            loop_.queueInLoop([done, result]() { done(result); });
        }).detach();
    }

    // -- I/O thread pool --------------------------------------------------------

    // Sets the number of I/O worker threads. Must be called before run().
    // 0 (default) means single-threaded: nextLoop() returns the main loop.
    void setThreadNum(int n);

    // Returns the next worker loop in round-robin order.
    // Returns the main loop when threadNum == 0.
    // call in loop thread only
    EvEventLoop* nextLoop();

    // -- Access to the underlying loop ------------------------------------------
    // Use this pointer when constructing EvTcpAcceptor, EvTcpConnection, etc.
    EvEventLoop* loop();

protected:
    // -- Lifecycle hooks --------------------------------------------------------

    // Called once on the loop thread immediately before the event loop starts.
    // Override to set up acceptors, connectors, etc.
    virtual void onStart() {}

    // Called once on the loop thread immediately after the event loop exits.
    // Override to release resources.
    virtual void onStop() {}

    // -- Signal hook ------------------------------------------------------------

    // Called on the loop thread whenever a watched signal is raised.
    // Watched signals by default: SIGINT, SIGTERM, SIGHUP.
    // Default: SIGINT / SIGTERM → quit(); others ignored.
    // Call EvApp::handleSignal(signum) from overrides to keep the default
    // behaviour for signals you do not handle yourself.
    virtual void handleSignal(int signum);

private:
    void installDefaultSignals();
    void applyConfig(const EvConfig& cfg);

    EvEventLoop                      loop_;
    std::unique_ptr<EvEventLoopPool> pool_;
    int                              threadNum_       {0};
    std::atomic<bool>                running_         {false};
    std::string                      name_;
    // Kept alive for the duration of the process because EvLogger::useSyslog
    // stores a raw pointer to the ident string.
    std::string                      syslogIdentBuf_;
};

}  // namespace framework
}  // namespace cppev
