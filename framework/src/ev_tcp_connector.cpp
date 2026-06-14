#include <ev_tcp_connector.h>
#include <ev_dns_resolver.h>

#include <algorithm>   // std::min
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <netdb.h>         // gai_strerror
#include <sys/socket.h>
#include <unistd.h>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// static helpers
// ---------------------------------------------------------------------------

int EvTcpConnector::createSocket() const {
    int fd = ::socket(addr_.domain(), addr_.type(), 0);
    if (fd < 0) {
        ::perror("EvTcpConnector: socket");
        ::abort();
    }
    return fd;
}

void EvTcpConnector::setNonBlockCloexec(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

// ---------------------------------------------------------------------------
// EvTcpConnector
// ---------------------------------------------------------------------------

EvTcpConnector::EvTcpConnector(EvEventLoop* loop, const EvSockAddr& addr)
    : loop_(loop)
    , originalAddr_(addr)
    , addr_(addr)
{}

EvTcpConnector::~EvTcpConnector() {
    // stop() covers kResolving (cancel DNS), kConnecting (has live channel +
    // open fd), and kFailed (no channel, needs state reset).  For
    // kDisconnected and kConnected the call is a no-op.
    stop();
}

void EvTcpConnector::setConnectedCallback(ConnectedCallback cb) {
    connectedCb_ = std::move(cb);
}

void EvTcpConnector::setFailedCallback(FailedCallback cb) {
    failedCb_ = std::move(cb);
}

void EvTcpConnector::setReconnectPolicy(const EvReconnectPolicy& policy) {
    policy_       = policy;
    hasPolicy_    = true;
    currentDelay_ = policy_.initialDelaySec;
    retryCount_   = 0;
}

void EvTcpConnector::setDnsResolver(EvDnsResolver* resolver) {
    resolver_ = resolver;
}

void EvTcpConnector::setConnectTimeout(double sec) {
    connectTimeoutSec_ = sec;
}

// ---------------------------------------------------------------------------
// connect / stop / reconnect
// ---------------------------------------------------------------------------

void EvTcpConnector::connect() {
    assert(state_ == kDisconnected);

    if (!addr_.needsResolve()) {
        doConnect();
        return;
    }

    // Hostname needs DNS resolution.  Resolve on a worker thread; the
    // callback is delivered back on the loop thread via queueInLoop().
    if (!resolver_) {
        resolver_ = EvDnsResolver::getForLoop(loop_);
    }

    setState(kResolving);

    // resolveCancelled_ guards against dangling 'this' if the connector is
    // destroyed or stop() is called before the DNS callback fires.
    resolveCancelled_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> cancelled = resolveCancelled_;

    resolveId_ = resolver_->resolve(
        addr_.hostname(), addr_.port(), addr_.type(),
        [this, cancelled](const EvDnsResolver::Result& r) {
            if (cancelled->load()) {
                return;
            }
            onResolveDone(cancelled, r.err, r.addrs);
        });
}

void EvTcpConnector::stop() {
    // Cancel any pending retry timer first so it cannot fire after stop().
    if (retryTimer_.isValid()) {
        loop_->cancelTimer(retryTimer_);
        retryTimer_ = EvTimerId();
    }
    cancelConnectTimer();

    if (state_ == kResolving) {
        // Cancel the pending DNS request and mark our callback as dead.
        if (resolveCancelled_) {
            resolveCancelled_->store(true);
        }
        if (resolver_ && resolveId_ != 0) {
            resolver_->cancel(resolveId_);
        }
        resolveId_ = 0;
        resolveCancelled_.reset();
        setState(kDisconnected);
    } else if (state_ == kConnecting) {
        // Live channel watching EPOLLOUT: detach from poller and close fd.
        cleanup();
        ::close(fd_);
        fd_ = -1;
        setState(kDisconnected);
    } else if (state_ == kFailed) {
        // channel is already gone (cleanup() ran in handleError/handleWrite),
        // but normalise state so the object is ready for a future connect().
        setState(kDisconnected);
    }
    // kDisconnected / kConnected: nothing to do.
}

void EvTcpConnector::reconnect() {
    // Thread-safe: dispatch to the loop thread so that stop()/connect()
    // always run on the loop thread as required.
    loop_->runInLoop([this]() {
        stop();
        // Reset retry state so the next failure sequence starts fresh.
        resetRetryState();
        // Restore the original address so that hostname addresses are
        // re-resolved on each reconnect, respecting DNS TTL changes.
        addr_ = originalAddr_;
        setState(kDisconnected);
        connect();
    });
}

// ---------------------------------------------------------------------------
// DNS result handler (called on the loop thread)
// ---------------------------------------------------------------------------

void EvTcpConnector::onResolveDone(const std::shared_ptr<std::atomic<bool>>& cancelled,
                                   int err, const std::vector<EvSockAddr>& addrs) {
    // Both this method and stop() run on the loop thread, so state_ is
    // consistent without additional locking.
    if (state_ != kResolving) {
        return;
    }
    resolveId_ = 0;

    if (err != 0) {
        ::fprintf(stderr, "EvTcpConnector: DNS resolve failed for '%s': %s\n",
                  addr_.hostname().c_str(), ::gai_strerror(err));
        setState(kFailed);
        handleFailure();
        return;
    }

    if (addrs.empty()) {
        ::fprintf(stderr, "EvTcpConnector: DNS returned no addresses for '%s'\n",
                  addr_.hostname().c_str());
        setState(kFailed);
        handleFailure();
        return;
    }

    // Use the first resolved address (typically the preferred family).
    addr_ = addrs[0];
    setState(kDisconnected);   // doConnect() asserts kDisconnected
    doConnect();

    (void)cancelled;
}

// ---------------------------------------------------------------------------
// non-blocking connect (called once addr_ is a concrete, resolved address)
// ---------------------------------------------------------------------------

void EvTcpConnector::doConnect() {
    assert(state_ == kDisconnected);

    fd_ = createSocket();
    setNonBlockCloexec(fd_);

    int ret = ::connect(fd_, addr_.addr(), addr_.addrLen());
    if (ret == 0) {
        // Immediate success (loopback to self, UNIX domain, etc.)
        setState(kConnected);
        resetRetryState();
        int connFd = fd_;
        fd_ = -1;
        if (connectedCb_) {
            connectedCb_(connFd);
        }
        return;
    }

    if (errno != EINPROGRESS) {
        ::perror("EvTcpConnector: connect");
        ::close(fd_);
        fd_ = -1;
        setState(kFailed);
        handleFailure();
        return;
    }

    // EINPROGRESS: wait for EPOLLOUT to confirm the connection.
    setState(kConnecting);
    channel_.reset(new EvChannel(loop_, fd_));
    channel_->setWriteCallback([this]() { handleWrite(); });
    channel_->setErrorCallback([this]() { handleError(); });
    channel_->enableWriting();
    armConnectTimer();
}

// ---------------------------------------------------------------------------
// private event handlers
// ---------------------------------------------------------------------------

void EvTcpConnector::handleWrite() {
    if (state_ != kConnecting) {
        return;
    }

    // Verify that the connection actually succeeded.
    int err = 0;
    socklen_t len = sizeof(err);
    ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);

    if (err != 0) {
        ::fprintf(stderr, "EvTcpConnector: connect failed: %s\n",
                  ::strerror(err));
        cancelConnectTimer();
        cleanup();
        ::close(fd_);
        fd_ = -1;
        setState(kFailed);
        handleFailure();
        return;
    }

    // Connection established — transfer fd ownership to the callback.
    cancelConnectTimer();
    cleanup();   // removes channel from poller; fd_ remains open
    setState(kConnected);
    resetRetryState();
    if (connectedCb_) {
        connectedCb_(fd_);
    }
    fd_ = -1;   // caller now owns fd
}

void EvTcpConnector::handleError() {
    if (state_ == kConnecting) {
        cancelConnectTimer();
        cleanup();
        ::close(fd_);
        fd_ = -1;
        setState(kFailed);
        handleFailure();
    }
}

// ---------------------------------------------------------------------------
// reconnect policy helpers
// ---------------------------------------------------------------------------

void EvTcpConnector::handleFailure() {
    if (!hasPolicy_ || policy_.maxRetries == 0) {
        // No policy or zero retries: fire failedCb_ immediately every time.
        if (failedCb_) {
            failedCb_();
        }
        return;
    }

    if (policy_.maxRetries > 0 && retryCount_ >= policy_.maxRetries) {
        // Exhausted all retries: notify caller and reset.
        resetRetryState();
        if (failedCb_) {
            failedCb_();
        }
        return;
    }

    // Schedule the next retry attempt.
    scheduleRetry();
}

void EvTcpConnector::scheduleRetry() {
    double delay = currentDelay_;

    ++retryCount_;
    if (policy_.exponential) {
        currentDelay_ = std::min(currentDelay_ * 2.0, policy_.maxDelaySec);
    }

    ::fprintf(stderr,
              "EvTcpConnector: retry %d/%s in %.1fs\n",
              retryCount_,
              policy_.maxRetries < 0 ? "inf" : std::to_string(policy_.maxRetries).c_str(),
              delay);

    // Reset state so connect() can be called when the timer fires.
    setState(kDisconnected);

    retryTimer_ = loop_->runAfter(delay, [this]() {
        // Guard: user may have called stop() or reconnect() already.
        if (state_ != kDisconnected) {
            return;
        }
        retryTimer_ = EvTimerId();
        addr_ = originalAddr_;   // restore hostname for re-resolution
        connect();
    });
}

void EvTcpConnector::resetRetryState() {
    retryCount_   = 0;
    currentDelay_ = hasPolicy_ ? policy_.initialDelaySec : 0.0;
}

// ---------------------------------------------------------------------------
// connect timeout helpers
// ---------------------------------------------------------------------------

void EvTcpConnector::armConnectTimer() {
    if (connectTimeoutSec_ <= 0.0) {
        return;
    }
    connectTimer_ = loop_->runAfter(connectTimeoutSec_, [this]() {
        onConnectTimeout();
    });
}

void EvTcpConnector::cancelConnectTimer() {
    if (connectTimer_.isValid()) {
        loop_->cancelTimer(connectTimer_);
        connectTimer_ = EvTimerId();
    }
}

void EvTcpConnector::onConnectTimeout() {
    if (state_ != kConnecting) {
        return;
    }
    connectTimer_ = EvTimerId();   // already fired; mark invalid
    ::fprintf(stderr,
              "EvTcpConnector: connect timed out after %.1fs\n",
              connectTimeoutSec_);
    cleanup();
    ::close(fd_);
    fd_ = -1;
    setState(kFailed);
    handleFailure();
}

// ---------------------------------------------------------------------------
// private helpers
// ---------------------------------------------------------------------------

void EvTcpConnector::setState(State s) {
    state_ = s;
}

void EvTcpConnector::cleanup() {
    if (channel_) {
        channel_->disableAll();
        channel_->remove();
        channel_.reset();
    }
    // fd_ is intentionally NOT closed here; see handleWrite() success path.
}

// ---------------------------------------------------------------------------
// state queries
// ---------------------------------------------------------------------------

bool EvTcpConnector::resolving()  const { return state_ == kResolving;  }
bool EvTcpConnector::connecting() const { return state_ == kConnecting; }
bool EvTcpConnector::connected()  const { return state_ == kConnected;  }

}  // namespace framework
}  // namespace cppev
