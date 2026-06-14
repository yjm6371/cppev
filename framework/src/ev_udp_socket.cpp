#include <ev_udp_socket.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

int EvUdpSocket::createSocket(const EvSockAddr& addr) {
    int fd = ::socket(addr.domain(), addr.type(), 0);
    if (fd < 0) {
        ::perror("EvUdpSocket: socket");
        ::abort();
    }

    int flags = ::fcntl(fd, F_GETFL, 0);
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);

    if (addr.needsBind()) {
        int reuse = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

        if (::bind(fd, addr.addr(), addr.addrLen()) != 0) {
            ::perror("EvUdpSocket: bind");
            ::close(fd);
            ::abort();
        }
    }
    return fd;
}

// ---------------------------------------------------------------------------
// EvUdpSocket
// ---------------------------------------------------------------------------

EvUdpSocket::EvUdpSocket(EvEventLoop* loop, const EvSockAddr& addr)
    : loop_(loop)
    , localAddr_(addr)
    , fd_(createSocket(addr))
    , channel_(new EvChannel(loop, fd_))
{
    channel_->setReadCallback([this](EvTimestamp /*ts*/) { handleRead(); });
}

EvUdpSocket::~EvUdpSocket() {
    channel_->disableAll();
    channel_->remove();
    ::close(fd_);
}

void EvUdpSocket::setRecvCallback(RecvCallback cb) {
    recvCb_ = std::move(cb);
}

void EvUdpSocket::start() {
    channel_->enableReading();
}

void EvUdpSocket::sendTo(const std::string& str, const EvSockAddr& dest) {
    sendTo(str.data(), str.size(), dest);
}

void EvUdpSocket::sendTo(const char* data, size_t len, const EvSockAddr& dest) {
    ssize_t n = ::sendto(fd_, data, len, 0, dest.addr(), dest.addrLen());
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        ::perror("EvUdpSocket: sendto");
    }
}

void EvUdpSocket::handleRead() {
    char             buf[65536];
    sockaddr_storage peerStorage;
    socklen_t        peerLen = sizeof(peerStorage);
    ::memset(&peerStorage, 0, sizeof(peerStorage));

    ssize_t n = ::recvfrom(fd_, buf, sizeof(buf), 0,
                           reinterpret_cast<sockaddr*>(&peerStorage), &peerLen);
    if (n > 0) {
        if (recvCb_) {
            EvSockAddr peer = EvSockAddr::fromRaw(peerStorage, peerLen,
                                                  localAddr_.type());
            recvCb_(buf, static_cast<size_t>(n), peer);
        }
    } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        ::perror("EvUdpSocket: recvfrom");
    }
}

}  // namespace framework
}  // namespace cppev
