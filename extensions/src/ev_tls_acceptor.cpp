#include "ev_tls_acceptor.h"

#include <memory>
#include <string>

namespace cppev {
namespace tls {

EvTlsAcceptor::EvTlsAcceptor(EvEventLoop* loop,
                             const framework::EvSockAddr& addr,
                             const EvTlsContext& ctx,
                             bool reusePort)
    : loop_(loop)
    , ctx_(ctx)
    , acceptor_(loop, addr, reusePort)
{
    acceptor_.setNewConnectionCallback(
        [this](int connFd, const framework::EvSockAddr& peer) {
            onNewConnection(connFd, peer);
        });
}

void EvTlsAcceptor::setNewTlsConnectionCallback(NewTlsConnectionCallback cb) {
    newTlsCb_ = std::move(cb);
}

void EvTlsAcceptor::listen() {
    acceptor_.listen();
}

bool EvTlsAcceptor::listening() const {
    return acceptor_.listening();
}

void EvTlsAcceptor::onNewConnection(int connFd,
                                    const framework::EvSockAddr& /*peer*/) {
    std::string name = "tls-conn-" + std::to_string(++connCounter_);
    std::shared_ptr<EvTlsConnection> conn =
        std::make_shared<EvTlsConnection>(loop_, connFd, ctx_, name);

    // Keep alive through the handshake; tie() alone only holds a weak_ptr.
    pending_[name] = conn;

    NewTlsConnectionCallback appCb = newTlsCb_;

    conn->setCloseCallback(
        [this](std::shared_ptr<EvTlsConnection> c) {
            pending_.erase(c->name());
        });

    conn->setHandshakeCallback(
        [this, appCb](std::shared_ptr<EvTlsConnection> c) {
            pending_.erase(c->name());
            if (appCb) {
                appCb(c);
            }
        });

    conn->start(EvTlsConnection::kServer);
}

}  // namespace tls
}  // namespace cppev
