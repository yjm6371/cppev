// ev_tls_connection.h — TLS connection: OpenSSL non-blocking handshake + I/O
//
// EvTlsConnection wraps a connected file descriptor together with an SSL*
// object.  It drives the TLS handshake and subsequent encrypted I/O entirely
// through the owning EvEventLoop, without blocking the loop thread.
//
// Lifecycle:
//   1. Construct from an already-connected fd and an EvTlsContext.
//   2. Set callbacks (message, close, writeComplete, handshake).
//   3. Call start(role) — role kServer calls SSL_accept, kClient calls SSL_connect.
//   4. After the handshake succeeds, handshakeCb_ fires and the connection
//      transitions to kConnected state.
//   5. Use send() from any thread to write encrypted data.
//   6. Teardown on EOF / error via handleClose().
//
// Ownership: manage with std::shared_ptr<EvTlsConnection>.
//
// Call in loop thread only — except send() which is thread-safe.
#pragma once

#include "ev_tls_context.h"

#include <ev_buffer.h>
#include <ev_channel.h>
#include <ev_event_loop.h>
#include <ev_timestamp.h>

#include <functional>
#include <memory>
#include <string>

namespace cppev {
namespace tls {

class EvTlsConnection
    : public std::enable_shared_from_this<EvTlsConnection> {
public:
    // Role determines whether SSL_accept or SSL_connect is used for the handshake.
    enum Role  { kServer, kClient };

    // Internal handshake/connection lifecycle state.
    enum State { kHandshaking, kConnected, kDisconnected };

    // Called when the TLS handshake completes successfully.
    using HandshakeCallback =
        std::function<void(std::shared_ptr<EvTlsConnection>)>;

    // Called when application data arrives. The buffer holds all unread bytes;
    // the callback should consume them via retrieve*(). Thread: loop thread.
    using MessageCallback = std::function<void(
        std::shared_ptr<EvTlsConnection>, EvBuffer&, EvTimestamp)>;

    // Called when the connection is fully closed.
    using CloseCallback = std::function<void(
        std::shared_ptr<EvTlsConnection>)>;

    // Called when the output buffer is fully flushed after a send().
    using WriteCompleteCallback = std::function<void(
        std::shared_ptr<EvTlsConnection>)>;

    EvTlsConnection(EvEventLoop* loop, int fd,
                    const EvTlsContext& ctx,
                    const std::string& name = "");
    ~EvTlsConnection();

    EvTlsConnection(const EvTlsConnection&)            = delete;
    EvTlsConnection& operator=(const EvTlsConnection&) = delete;

    void setHandshakeCallback(HandshakeCallback cb);
    void setMessageCallback(MessageCallback cb);
    void setCloseCallback(CloseCallback cb);
    void setWriteCompleteCallback(WriteCompleteCallback cb);

    // Optional client-side SNI and hostname verification.
    // Call before start(kClient). When hostname is empty (default), neither SNI
    // nor hostname checking is applied — existing behaviour is unchanged.
    // verifyHostname: when true, the peer certificate must match hostname.
    void setServerName(const std::string& hostname, bool verifyHostname = true);

    // Begins the TLS handshake. Must be called exactly once, in the loop thread,
    // after all callbacks and optional setServerName() have been set.
    void start(Role role);

    // Sends data. Thread-safe: if called outside the loop thread the data is
    // copied and dispatched via runInLoop().
    void send(const char* data, size_t len);
    void send(const std::string& str);

    // Initiates a graceful shutdown (sends TLS close_notify, then TCP FIN).
    // Call in loop thread only.
    void shutdown();

    // Immediately closes the connection regardless of pending output data.
    // Call in loop thread only.
    void forceClose();

    // -- State queries ----------------------------------------------------------
    const std::string& name()      const { return name_; }
    EvEventLoop*       ownerLoop() const { return loop_; }
    bool               connected() const { return state_ == kConnected; }

private:
    void doHandshake();
    void handleRead(EvTimestamp ts);
    void handleWrite();
    void handleClose();
    void handleError();

    // Always executes in the loop thread (dispatched via runInLoop if needed).
    void sendInLoop(const char* data, size_t len);

    EvEventLoop*               loop_;
    std::string                name_;
    int                        fd_;
    SSL*                       ssl_;
    std::unique_ptr<EvChannel> channel_;
    EvBuffer                   inputBuf_;
    EvBuffer                   outputBuf_;
    Role                       role_        {kClient};
    State                      state_       {kHandshaking};
    bool                       shutdownPending_ {false};
    std::string                serverName_;
    bool                       verifyHostname_ {true};

    HandshakeCallback     handshakeCb_;
    MessageCallback       messageCb_;
    CloseCallback         closeCb_;
    WriteCompleteCallback writeCompleteCb_;
};

}  // namespace tls
}  // namespace cppev
