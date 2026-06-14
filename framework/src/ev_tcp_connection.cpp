#include <ev_tcp_connection.h>

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <sys/socket.h>
#include <unistd.h>

namespace cppev {
namespace framework {

EvTcpConnection::EvTcpConnection(EvEventLoop* loop, int fd,
                                 const std::string& name)
    : loop_(loop)
    , name_(name)
    , fd_(fd)
    , channel_(new EvChannel(loop, fd))
{
    channel_->setReadCallback([this](EvTimestamp ts) { handleRead(ts); });
    channel_->setWriteCallback([this]() { handleWrite(); });
    channel_->setCloseCallback([this]() { handleClose(); });
    channel_->setErrorCallback([this]() { handleError(); });
}

EvTcpConnection::~EvTcpConnection() {
    assert(!connected_);   // start() → handleClose() must have run first
    ::close(fd_);
}

void EvTcpConnection::setMessageCallback(MessageCallback cb) {
    messageCb_ = std::move(cb);
}

void EvTcpConnection::setCloseCallback(CloseCallback cb) {
    closeCb_ = std::move(cb);
}

void EvTcpConnection::setWriteCompleteCallback(WriteCompleteCallback cb) {
    writeCompleteCb_ = std::move(cb);
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void EvTcpConnection::start() {
    assert(!connected_);
    connected_ = true;
    // tie() ensures the connection stays alive throughout handleEvent().
    channel_->tie(shared_from_this());
    channel_->enableReading();
}

void EvTcpConnection::shutdown() {
    if (!connected_) {
        return;
    }
    if (channel_->isWriting()) {
        // Defer FIN until the output buffer is fully flushed.
        shutdownPending_ = true;
    } else {
        ::shutdown(fd_, SHUT_WR);
    }
}

void EvTcpConnection::forceClose() {
    if (connected_) {
        handleClose();
    }
}

// ---------------------------------------------------------------------------
// send
// ---------------------------------------------------------------------------

void EvTcpConnection::send(const std::string& str) {
    send(str.data(), str.size());
}

void EvTcpConnection::send(const char* data, size_t len) {
    if (!connected_) {
        return;
    }
    if (loop_->isInLoopThread()) {
        sendInLoop(data, len);
    } else {
        // Copy the data so the lambda can safely capture it across threads.
        std::string buf(data, len);
        loop_->runInLoop([this, buf]() {
            sendInLoop(buf.data(), buf.size());
        });
    }
}

void EvTcpConnection::sendInLoop(const char* data, size_t len) {
    if (!connected_) {
        return;
    }

    ssize_t written = 0;

    // If there is nothing already buffered, try a direct write first to avoid
    // an unnecessary trip through epoll.
    if (!channel_->isWriting() && outputBuf_.readableBytes() == 0) {
        written = ::write(fd_, data, len);
        if (written < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                written = 0;
            } else {
                ::perror("EvTcpConnection: write");
                handleError();
                return;
            }
        } else if (static_cast<size_t>(written) == len) {
            // All data sent immediately.
            if (writeCompleteCb_) {
                std::shared_ptr<EvTcpConnection> self = shared_from_this();
                loop_->queueInLoop([self]() {
                    if (self->writeCompleteCb_) {
                        self->writeCompleteCb_(self);
                    }
                });
            }
            return;
        }
    }

    // Buffer whatever did not make it out in the direct write.
    size_t remaining = len - static_cast<size_t>(written);
    outputBuf_.append(data + written, remaining);
    if (!channel_->isWriting()) {
        channel_->enableWriting();
    }
}

// ---------------------------------------------------------------------------
// Event handlers
// ---------------------------------------------------------------------------

void EvTcpConnection::handleRead(EvTimestamp ts) {
    int savedErrno = 0;
    ssize_t n = inputBuf_.readFd(fd_, &savedErrno);
    if (n > 0) {
        if (messageCb_) {
            messageCb_(shared_from_this(), inputBuf_, ts);
        }
    } else if (n == 0) {
        handleClose();
    } else {
        if (savedErrno != EAGAIN && savedErrno != EWOULDBLOCK) {
            errno = savedErrno;
            ::perror("EvTcpConnection: readFd");
            handleError();
        }
    }
}

void EvTcpConnection::handleWrite() {
    if (!channel_->isWriting()) {
        return;
    }
    ssize_t n = ::write(fd_, outputBuf_.peek(), outputBuf_.readableBytes());
    if (n > 0) {
        outputBuf_.retrieve(static_cast<size_t>(n));
        if (outputBuf_.readableBytes() == 0) {
            channel_->disableWriting();
            if (writeCompleteCb_) {
                std::shared_ptr<EvTcpConnection> self = shared_from_this();
                loop_->queueInLoop([self]() {
                    if (self->writeCompleteCb_) {
                        self->writeCompleteCb_(self);
                    }
                });
            }
            if (shutdownPending_) {
                ::shutdown(fd_, SHUT_WR);
            }
        }
    } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        ::perror("EvTcpConnection: write");
        handleError();
    }
}

void EvTcpConnection::handleClose() {
    if (!connected_) {
        return;
    }
    connected_ = false;
    channel_->disableAll();
    channel_->remove();
    if (closeCb_) {
        closeCb_(shared_from_this());
    }
}

void EvTcpConnection::handleError() {
    // Treat errors as close — tear down the connection.
    handleClose();
}

// ---------------------------------------------------------------------------
// State queries
// ---------------------------------------------------------------------------

const std::string& EvTcpConnection::name() const      { return name_; }
EvEventLoop*       EvTcpConnection::ownerLoop() const  { return loop_; }
bool               EvTcpConnection::connected() const  { return connected_; }

}  // namespace framework
}  // namespace cppev
