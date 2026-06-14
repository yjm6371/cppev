// ev_tcp_acceptor.h — TCP listen socket wrapped around EvChannel
//
// Listens on a given address and fires a callback for each accepted connection.
// The caller is responsible for creating and managing the connection object.
//
// The bind address is described by an EvSockAddr, which abstracts over address
// families (AF_INET, AF_INET6, AF_UNIX) and socket types (SOCK_STREAM,
// SOCK_SEQPACKET, …).
//
// Usage:
//   EvTcpAcceptor acc(app.loop(), EvSockAddr::ipv4("0.0.0.0", 9000));
//   acc.setNewConnectionCallback([](int fd, const EvSockAddr& peer) {
//       // create EvTcpConnection, call conn->start()...
//   });
//   acc.listen();   // call in loop thread
//
//   // UNIX domain SOCK_SEQPACKET example:
//   EvTcpAcceptor acc(app.loop(),
//                     EvSockAddr::unixDomain("/tmp/myapp.sock",
//                                           SOCK_SEQPACKET));
//
// call in loop thread only — all methods must run on the owning loop thread.
#pragma once

#include <ev_sock_addr.h>

#include <ev_channel.h>
#include <ev_event_loop.h>

#include <functional>
#include <memory>

namespace cppev {
namespace framework {

class EvTcpAcceptor {
public:
    // peer carries the accepted connection's remote address (and the same
    // domain/type as the listen socket).  It is a value copy — safe to store.
    using NewConnectionCallback =
        std::function<void(int connFd, const EvSockAddr& peer)>;

    // Constructs the listen socket and binds to the address in addr.
    // reusePort: enables SO_REUSEPORT (useful when multiple threads each own
    // an acceptor on the same port for kernel-level load balancing).
    // Note: SO_REUSEPORT is silently ignored for AF_UNIX sockets.
    EvTcpAcceptor(EvEventLoop* loop, const EvSockAddr& addr,
                  bool reusePort = false);
    ~EvTcpAcceptor();

    EvTcpAcceptor(const EvTcpAcceptor&)            = delete;
    EvTcpAcceptor& operator=(const EvTcpAcceptor&) = delete;

    // Sets the callback invoked for each new connection.
    // Must be called before listen().
    void setNewConnectionCallback(NewConnectionCallback cb);

    // Calls ::listen() and registers the accept channel with the poller.
    // Call in loop thread only.
    void listen();

    bool listening() const;

private:
    void handleRead();

    int createAndBindSocket(bool reusePort) const;

    EvEventLoop*               loop_;
    EvSockAddr                 addr_;
    int                        listenFd_;
    std::unique_ptr<EvChannel> acceptChannel_;
    NewConnectionCallback      newConnCb_;
    bool                       listening_ {false};
};

}  // namespace framework
}  // namespace cppev
