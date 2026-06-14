// ev_tls_connector.h — TLS client connector: TCP connect + TLS handshake
//
// EvTlsConnector wraps an EvTcpConnector and inserts a TLS handshake after the
// TCP connection is established.  On success it delivers a fully handshaked
// EvTlsConnection to the application via ConnectedCallback.
//
// Reconnect policy:
//   Call setReconnectPolicy() to enable automatic retry with optional
//   exponential back-off.  Both TCP connect failures and TLS handshake
//   failures are counted against the policy.  failedCb_ fires only when all
//   retries are exhausted (or never, when maxRetries == -1).  Without a
//   policy the original behaviour is preserved.
//   Note: do NOT also set a policy on the inner EvTcpConnector; the outer
//   EvTlsConnector manages all retries for the whole connection attempt.
//
// State machine:
//
//   kDisconnected
//     | connect()
//     v
//   kConnecting   — TCP connect in progress (EvTcpConnector)
//     |               optional connect-timeout: see setConnectTimeout() on inner connector
//     | TCP established
//     v
//   kHandshaking  — TLS handshake in progress (EvTlsConnection::start)
//     |               optional handshake-timeout timer armed here
//     +- handshake ok      -> kConnected  -> connectedCb_(EvTlsConnection)
//     +- handshake err/eof -> kFailed     -> handleFailure()
//     +- timeout fires     -> kFailed     -> handleFailure()
//
// Handshake timeout:
//   Call setHandshakeTimeout(sec) before connect() to limit the TLS handshake
//   phase.  On expiry the pending connection is force-closed and
//   handleFailure() is invoked.  sec == 0 (default) disables the timeout.
//
// Connect timeout (TCP phase):
//   Call connector().setConnectTimeout(sec) on the inner TCP connector.
//   This is separate because DNS resolution is not covered by either timer.
//
// Call in loop thread only — all methods must run on the owning loop thread,
// except reconnect() which dispatches via runInLoop().
#pragma once

#include "ev_tls_connection.h"
#include "ev_tls_context.h"

#include <ev_sock_addr.h>
#include <ev_tcp_connector.h>
#include <ev_timer_id.h>

#include <ev_event_loop.h>

#include <functional>
#include <memory>
#include <string>

namespace cppev {
namespace tls {

class EvTlsConnector {
public:
    // Delivered after the TLS handshake succeeds; the connection is ready for
    // application-level data.
    using ConnectedCallback =
        std::function<void(std::shared_ptr<EvTlsConnection>)>;

    // Called when either the TCP connect or the TLS handshake fails.
    // Without a reconnect policy: called on every failure.
    // With a reconnect policy: called only when all retries are exhausted.
    using FailedCallback = std::function<void()>;

    EvTlsConnector(EvEventLoop* loop, const framework::EvSockAddr& addr,
                   const EvTlsContext& ctx);

    EvTlsConnector(const EvTlsConnector&)            = delete;
    EvTlsConnector& operator=(const EvTlsConnector&) = delete;

    void setConnectedCallback(ConnectedCallback cb);
    void setFailedCallback(FailedCallback cb);

    // Optional client-side SNI and hostname verification for the next connect().
    // Empty hostname (default) leaves behaviour unchanged.
    void setServerName(const std::string& hostname, bool verifyHostname = true);

    // Enables automatic retry with the given back-off policy.
    // Must be called before connect().
    // Call in loop thread only.
    void setReconnectPolicy(const framework::EvReconnectPolicy& policy);

    // Sets the maximum time (in seconds) allowed for the TLS handshake phase
    // (after TCP is established).  A value of 0 (default) disables the timeout.
    // Must be called before connect().
    // Call in loop thread only.
    void setHandshakeTimeout(double sec);

    // Returns a reference to the underlying TCP connector so callers can
    // configure connect-level options such as setConnectTimeout().
    // Call in loop thread only.
    framework::EvTcpConnector& tcpConnector() { return connector_; }

    // Opens a socket and starts the TCP connect attempt.
    // Call in loop thread only.
    void connect();

    // Cancels an in-progress connect/handshake attempt and resets to
    // kDisconnected.  Also cancels any pending retry timer.
    // Call in loop thread only.
    void stop();

    // Resets to kDisconnected and calls connect() again immediately, bypassing
    // any in-progress retry timer.  Also resets the retry counter.
    // Thread-safe: safe to call from the EvTlsConnection close callback.
    void reconnect();

private:
    // Called by the inner EvTcpConnector when TCP is established.
    void onTcpConnected(int connFd);

    // Called by the inner EvTcpConnector when TCP connect fails.
    void onTcpFailed();

    // Called by EvTlsConnection when the TLS handshake completes.
    void onHandshake(std::shared_ptr<EvTlsConnection> conn);

    // Dispatches a single connect/handshake failure: schedules a retry or
    // fires failedCb_ depending on the active reconnect policy.
    void handleFailure();

    // Schedules a retry timer, advances retry counter and delay.
    void scheduleRetry();

    // Resets retry counter and current delay to initial values.
    void resetRetryState();

    // Arms / cancels the handshake-timeout timer.
    void armHandshakeTimer();
    void cancelHandshakeTimer();

    // Fired when the handshake-timeout timer expires.
    void onHandshakeTimeout();

    EvEventLoop*                          loop_;
    EvTlsContext                          ctx_;
    framework::EvTcpConnector             connector_;
    std::shared_ptr<EvTlsConnection>      pending_;

    ConnectedCallback connectedCb_;
    FailedCallback    failedCb_;
    std::string       serverName_;
    bool              verifyHostname_ {true};

    framework::EvReconnectPolicy policy_;
    bool                         hasPolicy_    {false};
    int                          retryCount_   {0};
    double                       currentDelay_ {0.0};
    EvTimerId                    retryTimer_;

    double                       handshakeTimeoutSec_ {0.0};
    EvTimerId                    handshakeTimer_;
};

}  // namespace tls
}  // namespace cppev
