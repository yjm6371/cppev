// ev_tls_acceptor.h — TLS listen socket, server-side counterpart of EvTcpAcceptor
//
// EvTlsAcceptor wraps an EvTcpAcceptor and inserts a TLS handshake for every
// accepted TCP connection.  Once the handshake succeeds, it delivers a fully
// established EvTlsConnection to the application via NewTlsConnectionCallback.
//
// Usage:
//   EvTlsContext ctx = EvTlsContext::server("server.crt", "server.key");
//   EvTlsAcceptor acc(loop, EvSockAddr::ipv4("0.0.0.0", 8443), ctx);
//   acc.setNewTlsConnectionCallback([](std::shared_ptr<EvTlsConnection> conn) {
//       conn->setMessageCallback(...);
//       // conn is already past the handshake and ready for data
//   });
//   acc.listen();
//
// Call in loop thread only — all methods must run on the owning loop thread.
#pragma once

#include "ev_tls_connection.h"
#include "ev_tls_context.h"

#include <ev_sock_addr.h>
#include <ev_tcp_acceptor.h>

#include <ev_event_loop.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

namespace cppev {
namespace tls {

class EvTlsAcceptor {
public:
    // Delivered after the TLS handshake succeeds; the connection is ready for
    // application-level data at this point.
    using NewTlsConnectionCallback =
        std::function<void(std::shared_ptr<EvTlsConnection>)>;

    // Constructs the acceptor and binds to addr.
    // reusePort: enables SO_REUSEPORT — useful when multiple loops each own
    // an acceptor on the same port for kernel-level load balancing.
    EvTlsAcceptor(EvEventLoop* loop, const framework::EvSockAddr& addr,
                  const EvTlsContext& ctx, bool reusePort = false);

    EvTlsAcceptor(const EvTlsAcceptor&)            = delete;
    EvTlsAcceptor& operator=(const EvTlsAcceptor&) = delete;

    // Sets the callback invoked after each successful TLS handshake.
    // Must be called before listen().
    void setNewTlsConnectionCallback(NewTlsConnectionCallback cb);

    // Starts listening and registers the accept channel with the poller.
    // Call in loop thread only.
    void listen();

    bool listening() const;

private:
    // Called by the inner EvTcpAcceptor for each accepted TCP fd.
    void onNewConnection(int connFd, const framework::EvSockAddr& peer);

    EvEventLoop*                          loop_;
    EvTlsContext                          ctx_;
    framework::EvTcpAcceptor              acceptor_;
    NewTlsConnectionCallback              newTlsCb_;
    // Holds connections until the TLS handshake completes or fails.
    std::map<std::string, std::shared_ptr<EvTlsConnection>> pending_;
    int                                   connCounter_ {0};
};

}  // namespace tls
}  // namespace cppev
