// ev_tcp_connector.h — non-blocking connect wrapped around EvChannel
//
// EvTcpConnector is the client-side counterpart of EvTcpAcceptor.  It owns
// the socket/connect state machine and fires a callback once the outgoing
// connection is established, handing the connected fd to the caller so that
// an EvTcpConnection can be constructed from it.
//
// The target address is described by an EvSockAddr, which abstracts over
// address families (AF_INET, AF_INET6, AF_UNIX) and socket types
// (SOCK_STREAM, SOCK_SEQPACKET, ...).
//
// DNS resolution:
//   When the target EvSockAddr was constructed with EvSockAddr::host() or
//   EvSockAddr::fromHostOrIp() and the host string is a hostname (not a
//   literal IP), connect() automatically resolves the hostname via
//   EvDnsResolver without blocking the event loop.  On reconnect() the
//   hostname is re-resolved, honouring potential DNS changes.
//
// Reconnect policy:
//   Call setReconnectPolicy() to enable automatic retry with optional
//   exponential back-off.  When a policy is set, the connector retries
//   internally and failedCb_ is only called when all retries are exhausted
//   (or never, when maxRetries == -1).  Without a policy the original
//   behaviour is preserved: failedCb_ fires on every failure and the caller
//   decides whether to call reconnect().
//
// Non-blocking connect state machine:
//
//   kDisconnected
//     | connect()
//     v
//   kResolving    — EvDnsResolver in flight (only when addr.needsResolve())
//     | resolve ok
//     v
//   kConnecting   — EINPROGRESS, EvChannel watches EPOLLOUT
//     |               optional connect-timeout timer armed here
//     | EPOLLOUT fires -> getsockopt(SO_ERROR)
//     +- SO_ERROR == 0  -> kConnected  -> connectedCb_(fd)  (fd ownership moves out)
//     +- SO_ERROR != 0  -> kFailed     -> handleFailure()
//     +- timeout fires  -> kFailed     -> handleFailure()
//   kResolving / kConnecting on failure -> kFailed -> handleFailure()
//
// Connect timeout:
//   Call setConnectTimeout(sec) before connect() to cap the time spent in
//   kConnecting.  When the timer fires the connect attempt is treated as a
//   failure and handleFailure() is called (which either fires failedCb_ or
//   schedules an automatic retry according to the active reconnect policy).
//   sec == 0 (default) means no timeout.
//
// Reconnect:
//   Call reconnect() from any state (typically from the EvTcpConnection close
//   callback) to reset the state machine and issue a new connect() immediately.
//
// Ownership:
//   The caller retains ownership of EvTcpConnector (typically the same scope
//   as EvApp).  Once connectedCb_ fires, the connector releases the fd; the
//   caller is responsible for wrapping it in an EvTcpConnection.
//
// Call in loop thread only — all methods must run on the owning loop thread,
// except reconnect() which is thread-safe via runInLoop().
#pragma once

#include <ev_sock_addr.h>
#include <ev_timer_id.h>

#include <ev_channel.h>
#include <ev_event_loop.h>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace cppev {
namespace framework {

class EvDnsResolver;   // forward declaration — full header included in .cpp

// ---------------------------------------------------------------------------
// EvReconnectPolicy — optional automatic retry with back-off
// ---------------------------------------------------------------------------

struct EvReconnectPolicy {
    // Delay before the first automatic retry attempt.
    double initialDelaySec  {1.0};

    // Upper bound on the per-attempt delay (only relevant when exponential
    // is true; fixed delay is always initialDelaySec).
    double maxDelaySec      {30.0};

    // Maximum number of retry attempts.  -1 means retry indefinitely.
    // When maxRetries == 0 no automatic retry is performed and failedCb_
    // fires immediately on every failure (same as no policy).
    int    maxRetries       {-1};

    // When true, delay doubles after each failed attempt (capped at
    // maxDelaySec).  When false, every retry uses initialDelaySec.
    bool   exponential      {false};
};

// ---------------------------------------------------------------------------
// EvTcpConnector
// ---------------------------------------------------------------------------

class EvTcpConnector {
public:
    // connFd has O_NONBLOCK | FD_CLOEXEC set.  Caller must wrap it in an
    // EvTcpConnection and call conn->start() in the loop thread.
    using ConnectedCallback = std::function<void(int connFd)>;

    // Called when the connect attempt fails (DNS, TCP connect, or both).
    // Without a reconnect policy: called on every failure.
    // With a reconnect policy: called only when all retries are exhausted
    //   (or immediately when maxRetries == 0).
    using FailedCallback = std::function<void()>;

    // addr encapsulates the target address, address family, and socket type.
    // Does NOT open a socket yet; call connect() to start the attempt.
    // addr may be an unresolved hostname (needsResolve() == true); in that
    // case DNS resolution is performed automatically inside connect().
    EvTcpConnector(EvEventLoop* loop, const EvSockAddr& addr);
    ~EvTcpConnector();

    EvTcpConnector(const EvTcpConnector&)            = delete;
    EvTcpConnector& operator=(const EvTcpConnector&) = delete;

    void setConnectedCallback(ConnectedCallback cb);
    void setFailedCallback(FailedCallback cb);

    // Enables automatic retry with the given back-off policy.
    // Must be called before connect().
    // Call in loop thread only.
    void setReconnectPolicy(const EvReconnectPolicy& policy);

    // Override the EvDnsResolver used for hostname resolution.
    // When not set, the shared per-loop resolver (EvDnsResolver::getForLoop)
    // is used automatically.  Call before connect().
    // Call in loop thread only.
    void setDnsResolver(EvDnsResolver* resolver);

    // Sets the maximum time (in seconds) allowed for the TCP connection to be
    // established (kConnecting state only; DNS resolution is not covered).
    // A value of 0 (default) disables the timeout.
    // Must be called before connect().
    // Call in loop thread only.
    void setConnectTimeout(double sec);

    // Opens a new socket and issues a non-blocking connect().
    // If the address needs DNS resolution, resolves first without blocking.
    // Call in loop thread only.
    void connect();

    // Cancels an in-progress resolve / connect attempt, resets state to
    // kDisconnected, and cancels any pending retry timer.  Safe to call from
    // any state; no-op when kDisconnected or kConnected.
    // Call in loop thread only.
    void stop();

    // Resets to kDisconnected and calls connect() again immediately, bypassing
    // any in-progress retry timer.  Also resets the retry counter so the next
    // failure sequence starts fresh.
    // Thread-safe: safe to call from the EvTcpConnection close callback.
    void reconnect();

    // -- State queries ----------------------------------------------------------
    bool resolving()  const;
    bool connecting() const;
    bool connected()  const;

private:
    enum State { kDisconnected, kResolving, kConnecting, kConnected, kFailed };

    int  createSocket() const;   // uses addr_.domain() / addr_.type()
    static void setNonBlockCloexec(int fd);

    void setState(State s);
    void doConnect();
    void onResolveDone(const std::shared_ptr<std::atomic<bool>>& cancelled,
                       int err, const std::vector<EvSockAddr>& addrs);
    void handleWrite();
    void handleError();
    void cleanup();        // detaches channel from poller; does NOT close fd_

    // Dispatches a single connect failure: schedules a retry or fires failedCb_.
    void handleFailure();

    // Schedules a retry timer according to the current policy delay, then
    // advances the retry counter and delay for the next attempt.
    void scheduleRetry();

    // Resets retry counter and current delay to their initial values.
    // Called after a successful connection.
    void resetRetryState();

    // Arms / cancels the connect-timeout timer.
    void armConnectTimer();
    void cancelConnectTimer();

    // Fired when the connect-timeout timer expires while in kConnecting.
    void onConnectTimeout();

    EvEventLoop*               loop_;
    EvSockAddr                 originalAddr_;  // preserved for reconnect()
    EvSockAddr                 addr_;          // working copy (updated after DNS)
    int                        fd_             {-1};
    State                      state_          {kDisconnected};
    std::unique_ptr<EvChannel> channel_;

    EvDnsResolver*             resolver_       {nullptr};
    uint64_t                   resolveId_      {0};
    // Shared cancellation flag: set by stop()/destructor so that a queued DNS
    // callback can safely detect that this connector is gone or stopped.
    std::shared_ptr<std::atomic<bool>> resolveCancelled_;

    EvReconnectPolicy policy_;
    bool              hasPolicy_    {false};
    int               retryCount_   {0};
    double            currentDelay_ {0.0};
    EvTimerId         retryTimer_;

    double            connectTimeoutSec_ {0.0};
    EvTimerId         connectTimer_;

    ConnectedCallback connectedCb_;
    FailedCallback    failedCb_;
};

}  // namespace framework
}  // namespace cppev
