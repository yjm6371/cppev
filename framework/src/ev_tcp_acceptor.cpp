#include <ev_tcp_acceptor.h>

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

static void setNonBlockCloexec(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

// ---------------------------------------------------------------------------
// EvTcpAcceptor
// ---------------------------------------------------------------------------

int EvTcpAcceptor::createAndBindSocket(bool reusePort) const {
    int fd = ::socket(addr_.domain(), addr_.type(), 0);
    if (fd < 0) {
        ::perror("EvTcpAcceptor: socket");
        ::abort();
    }

    int reuse = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (reusePort && addr_.domain() != AF_UNIX) {
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
    }

    setNonBlockCloexec(fd);

    if (::bind(fd, addr_.addr(), addr_.addrLen()) != 0) {
        ::perror("EvTcpAcceptor: bind");
        ::close(fd);
        ::abort();
    }
    return fd;
}

EvTcpAcceptor::EvTcpAcceptor(EvEventLoop* loop, const EvSockAddr& addr,
                              bool reusePort)
    : loop_(loop)
    , addr_(addr)
    , listenFd_(createAndBindSocket(reusePort))
    , acceptChannel_(new EvChannel(loop, listenFd_))
{
    acceptChannel_->setReadCallback(
        [this](EvTimestamp /*ts*/) { handleRead(); });
}

EvTcpAcceptor::~EvTcpAcceptor() {
    if (listening_) {
        acceptChannel_->disableAll();
        acceptChannel_->remove();
    }
    ::close(listenFd_);
}

void EvTcpAcceptor::setNewConnectionCallback(NewConnectionCallback cb) {
    newConnCb_ = std::move(cb);
}

void EvTcpAcceptor::listen() {
    assert(!listening_);
    if (::listen(listenFd_, 128) != 0) {
        ::perror("EvTcpAcceptor: listen");
        ::abort();
    }
    listening_ = true;
    acceptChannel_->enableReading();
}

bool EvTcpAcceptor::listening() const {
    return listening_;
}

void EvTcpAcceptor::handleRead() {
    sockaddr_storage peerStorage;
    socklen_t        peerLen = sizeof(peerStorage);
    ::memset(&peerStorage, 0, sizeof(peerStorage));

    int connFd = ::accept(listenFd_,
                          reinterpret_cast<sockaddr*>(&peerStorage), &peerLen);
    if (connFd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            ::perror("EvTcpAcceptor: accept");
        }
        return;
    }

    setNonBlockCloexec(connFd);

    if (newConnCb_) {
        // Reconstruct a peer EvSockAddr from the raw storage returned by
        // accept().  The listen socket's type is preserved since accept()
        // does not alter it.
        EvSockAddr peer = EvSockAddr::fromRaw(peerStorage, peerLen,
                                              addr_.type());
        newConnCb_(connFd, peer);
    } else {
        // No handler registered — close the fd immediately to avoid leaking.
        ::close(connFd);
    }
}

}  // namespace framework
}  // namespace cppev
