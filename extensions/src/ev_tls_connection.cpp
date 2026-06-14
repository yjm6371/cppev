#include "ev_tls_connection.h"

#include <openssl/err.h>
#include <openssl/ssl.h>

#include <cassert>
#include <cerrno>
#include <cstring>

#include <sys/socket.h>
#include <unistd.h>

namespace cppev {
namespace tls {

EvTlsConnection::EvTlsConnection(EvEventLoop* loop, int fd,
                                 const EvTlsContext& ctx,
                                 const std::string& name)
    : loop_(loop)
    , name_(name)
    , fd_(fd)
    , ssl_(SSL_new(ctx.get()))
    , channel_(new EvChannel(loop, fd))
    , state_(kHandshaking)
{
    assert(ssl_ != nullptr);
    SSL_set_fd(ssl_, fd_);

    channel_->setReadCallback(
        [this](EvTimestamp ts) {
            if (state_ == kHandshaking) {
                doHandshake();
            } else {
                handleRead(ts);
            }
        });
    channel_->setWriteCallback(
        [this]() {
            if (state_ == kHandshaking) {
                doHandshake();
            } else {
                handleWrite();
            }
        });
    channel_->setCloseCallback([this]() { handleClose(); });
    channel_->setErrorCallback([this]() { handleError(); });
}

EvTlsConnection::~EvTlsConnection() {
    SSL_free(ssl_);
    ::close(fd_);
}

void EvTlsConnection::setHandshakeCallback(HandshakeCallback cb) {
    handshakeCb_ = std::move(cb);
}

void EvTlsConnection::setMessageCallback(MessageCallback cb) {
    messageCb_ = std::move(cb);
}

void EvTlsConnection::setCloseCallback(CloseCallback cb) {
    closeCb_ = std::move(cb);
}

void EvTlsConnection::setWriteCompleteCallback(WriteCompleteCallback cb) {
    writeCompleteCb_ = std::move(cb);
}

void EvTlsConnection::setServerName(const std::string& hostname,
                                    bool verifyHostname) {
    serverName_ = hostname;
    verifyHostname_ = verifyHostname;
}

void EvTlsConnection::start(Role role) {
    loop_->assertInLoopThread();
    role_ = role;
    if (role_ == kServer) {
        SSL_set_accept_state(ssl_);
    } else {
        SSL_set_connect_state(ssl_);
        if (!serverName_.empty()) {
            if (SSL_set_tlsext_host_name(ssl_, serverName_.c_str()) != 1) {
                handleClose();
                return;
            }
            if (verifyHostname_) {
                if (SSL_set1_host(ssl_, serverName_.c_str()) != 1) {
                    handleClose();
                    return;
                }
            }
        }
    }
    channel_->tie(shared_from_this());
    channel_->enableReading();
    // Kick off the handshake immediately on the next writable event.
    channel_->enableWriting();
}

void EvTlsConnection::doHandshake() {
    int ret = SSL_do_handshake(ssl_);
    if (ret == 1) {
        // Handshake complete.
        state_ = kConnected;
        // No longer need to watch writes for handshake; reenable when data is pending.
        channel_->disableWriting();
        channel_->enableReading();
        if (handshakeCb_) {
            handshakeCb_(shared_from_this());
        }
        return;
    }

    int err = SSL_get_error(ssl_, ret);
    if (err == SSL_ERROR_WANT_READ) {
        channel_->enableReading();
        channel_->disableWriting();
    } else if (err == SSL_ERROR_WANT_WRITE) {
        channel_->enableWriting();
        channel_->disableReading();
    } else {
        // Fatal handshake error.
        handleClose();
    }
}

void EvTlsConnection::handleRead(EvTimestamp ts) {
    // SSL_read may need to write (renegotiation), but we keep things simple:
    // errors from WANT_WRITE during read are treated as recoverable — we
    // enable writing and wait for the next event.
    char extraBuf[65536];
    while (true) {
        int n = SSL_read(ssl_, extraBuf, sizeof(extraBuf));
        if (n > 0) {
            inputBuf_.append(extraBuf, static_cast<size_t>(n));
            continue;
        }
        int err = SSL_get_error(ssl_, n);
        if (err == SSL_ERROR_WANT_READ) {
            break;
        } else if (err == SSL_ERROR_WANT_WRITE) {
            channel_->enableWriting();
            break;
        } else if (err == SSL_ERROR_ZERO_RETURN) {
            // Peer sent close_notify.
            handleClose();
            return;
        } else {
            handleClose();
            return;
        }
    }

    if (inputBuf_.readableBytes() > 0 && messageCb_) {
        messageCb_(shared_from_this(), inputBuf_, ts);
    }
}

void EvTlsConnection::handleWrite() {
    if (state_ != kConnected) {
        return;
    }
    if (outputBuf_.readableBytes() == 0) {
        channel_->disableWriting();
        if (shutdownPending_) {
            shutdown();
        }
        return;
    }

    while (outputBuf_.readableBytes() > 0) {
        int n = SSL_write(ssl_,
                          outputBuf_.peek(),
                          static_cast<int>(outputBuf_.readableBytes()));
        if (n > 0) {
            outputBuf_.retrieve(static_cast<size_t>(n));
        } else {
            int err = SSL_get_error(ssl_, n);
            if (err == SSL_ERROR_WANT_WRITE) {
                break;
            } else if (err == SSL_ERROR_WANT_READ) {
                // Renegotiation: wait for read.
                channel_->enableReading();
                break;
            } else {
                handleClose();
                return;
            }
        }
    }

    if (outputBuf_.readableBytes() == 0) {
        channel_->disableWriting();
        if (writeCompleteCb_) {
            std::shared_ptr<EvTlsConnection> self = shared_from_this();
            loop_->queueInLoop(
                [self]() {
                    if (self->writeCompleteCb_) {
                        self->writeCompleteCb_(self);
                    }
                });
        }
        if (shutdownPending_) {
            shutdown();
        }
    }
}

void EvTlsConnection::handleClose() {
    loop_->assertInLoopThread();
    if (state_ == kDisconnected) {
        return;
    }
    state_ = kDisconnected;
    channel_->disableAll();
    channel_->remove();
    if (closeCb_) {
        closeCb_(shared_from_this());
    }
}

void EvTlsConnection::handleError() {
    handleClose();
}

void EvTlsConnection::send(const char* data, size_t len) {
    if (state_ != kConnected) {
        return;
    }
    if (loop_->isInLoopThread()) {
        sendInLoop(data, len);
    } else {
        std::string buf(data, len);
        loop_->runInLoop(
            [this, buf]() {
                sendInLoop(buf.data(), buf.size());
            });
    }
}

void EvTlsConnection::send(const std::string& str) {
    send(str.data(), str.size());
}

void EvTlsConnection::sendInLoop(const char* data, size_t len) {
    loop_->assertInLoopThread();
    if (state_ != kConnected) {
        return;
    }

    size_t written = 0;
    if (!channel_->isWriting() && outputBuf_.readableBytes() == 0) {
        int n = SSL_write(ssl_, data, static_cast<int>(len));
        if (n > 0) {
            written = static_cast<size_t>(n);
        } else {
            int err = SSL_get_error(ssl_, n);
            if (err != SSL_ERROR_WANT_WRITE && err != SSL_ERROR_WANT_READ) {
                handleClose();
                return;
            }
        }
    }

    if (written < len) {
        outputBuf_.append(data + written, len - written);
        if (!channel_->isWriting()) {
            channel_->enableWriting();
        }
    }
}

void EvTlsConnection::shutdown() {
    loop_->assertInLoopThread();
    if (state_ != kConnected) {
        return;
    }
    if (outputBuf_.readableBytes() > 0) {
        // Wait until all pending output is flushed.
        shutdownPending_ = true;
        return;
    }
    shutdownPending_ = false;
    SSL_shutdown(ssl_);
    // TCP half-close: stop writing but keep reading until peer closes.
    ::shutdown(fd_, SHUT_WR);
}

void EvTlsConnection::forceClose() {
    loop_->assertInLoopThread();
    handleClose();
}

}  // namespace tls
}  // namespace cppev
