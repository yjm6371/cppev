// ev_tcp_connection.h — RAII wrapper around an accepted / connected TCP socket
//
// EvTcpConnection encapsulates one connected fd together with:
//   - an EvChannel for event-driven I/O,
//   - an inputBuf_ for incoming data,
//   - an outputBuf_ for data pending to be written.
//
// Lifecycle:
//   1. Construct (typically from inside the acceptor callback).
//   2. Set callbacks (setMessageCallback, setCloseCallback, etc.).
//   3. Call start() once, in the owning loop thread — this registers the
//      channel with the poller and begins receiving read events.
//   4. Use send() from any thread to write data.
//   5. The connection tears itself down on EOF / error via handleClose().
//
// Ownership: manage with std::shared_ptr<EvTcpConnection>.  The channel
// uses tie() to extend the object's lifetime through callback dispatch.
#pragma once

#include <ev_buffer.h>
#include <ev_channel.h>
#include <ev_event_loop.h>
#include <ev_timestamp.h>

#include <functional>
#include <memory>
#include <string>

namespace cppev {
namespace framework {

class EvTcpConnection
    : public std::enable_shared_from_this<EvTcpConnection> {
public:
    // Called when data arrives. The buffer holds all unread bytes; the
    // callback should consume them via retrieve*(). Thread: loop thread.
    using MessageCallback = std::function<void(
        std::shared_ptr<EvTcpConnection>, EvBuffer&, EvTimestamp)>;

    // Called when the connection is closed (either by the peer or locally).
    using CloseCallback = std::function<void(
        std::shared_ptr<EvTcpConnection>)>;

    // Called when the output buffer is fully flushed after a send().
    using WriteCompleteCallback = std::function<void(
        std::shared_ptr<EvTcpConnection>)>;

    EvTcpConnection(EvEventLoop* loop, int fd,
                    const std::string& name = "");
    ~EvTcpConnection();

    EvTcpConnection(const EvTcpConnection&)            = delete;
    EvTcpConnection& operator=(const EvTcpConnection&) = delete;

    void setMessageCallback(MessageCallback cb);
    void setCloseCallback(CloseCallback cb);
    void setWriteCompleteCallback(WriteCompleteCallback cb);

    // Sends data. If called from the loop thread, writes directly; otherwise
    // the data is copied and dispatched via runInLoop(). Thread-safe.
    void send(const char* data, size_t len);
    void send(const std::string& str);

    // Initiates a graceful half-close (sends FIN after flushing the output
    // buffer). The connection remains readable until the peer closes.
    // Call in loop thread only.
    void shutdown();

    // Immediately closes the connection regardless of pending output data.
    // Call in loop thread only.
    void forceClose();

    // -- State queries ----------------------------------------------------------
    const std::string& name()      const;
    EvEventLoop*       ownerLoop() const;
    bool               connected() const;

    // Registers the channel with the poller. Must be called exactly once,
    // in the owning loop thread, after all callbacks have been set.
    void start();

private:
    void handleRead(EvTimestamp ts);
    void handleWrite();
    void handleClose();
    void handleError();

    // Always executes in the loop thread (dispatched via runInLoop if needed).
    void sendInLoop(const char* data, size_t len);

    EvEventLoop*               loop_;
    std::string                name_;
    int                        fd_;
    std::unique_ptr<EvChannel> channel_;
    EvBuffer                   inputBuf_;
    EvBuffer                   outputBuf_;
    bool                       connected_    {false};
    bool                       shutdownPending_ {false};

    MessageCallback       messageCb_;
    CloseCallback         closeCb_;
    WriteCompleteCallback writeCompleteCb_;
};

}  // namespace framework
}  // namespace cppev
