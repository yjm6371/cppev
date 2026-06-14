#include "ev_tls_connector.h"

#include <algorithm>   // std::min
#include <cstdio>
#include <memory>
#include <string>

namespace cppev {
namespace tls {

EvTlsConnector::EvTlsConnector(EvEventLoop* loop,
                               const framework::EvSockAddr& addr,
                               const EvTlsContext& ctx)
    : loop_(loop)
    , ctx_(ctx)
    , connector_(loop, addr)
{
    connector_.setConnectedCallback(
        [this](int connFd) {
            onTcpConnected(connFd);
        });
    connector_.setFailedCallback(
        [this]() {
            onTcpFailed();
        });
}

void EvTlsConnector::setConnectedCallback(ConnectedCallback cb) {
    connectedCb_ = std::move(cb);
}

void EvTlsConnector::setFailedCallback(FailedCallback cb) {
    failedCb_ = std::move(cb);
}

void EvTlsConnector::setServerName(const std::string& hostname,
                                   bool verifyHostname) {
    serverName_     = hostname;
    verifyHostname_ = verifyHostname;
}

void EvTlsConnector::setReconnectPolicy(const framework::EvReconnectPolicy& policy) {
    policy_       = policy;
    hasPolicy_    = true;
    currentDelay_ = policy_.initialDelaySec;
    retryCount_   = 0;
}

void EvTlsConnector::setHandshakeTimeout(double sec) {
    handshakeTimeoutSec_ = sec;
}

void EvTlsConnector::connect() {
    connector_.connect();
}

void EvTlsConnector::stop() {
    // Cancel any pending retry timer first.
    if (retryTimer_.isValid()) {
        loop_->cancelTimer(retryTimer_);
        retryTimer_ = EvTimerId();
    }
    cancelHandshakeTimer();
    pending_.reset();
    connector_.stop();
}

void EvTlsConnector::reconnect() {
    loop_->runInLoop([this]() {
        // Cancel retry timer and reset counter so next failure starts fresh.
        if (retryTimer_.isValid()) {
            loop_->cancelTimer(retryTimer_);
            retryTimer_ = EvTimerId();
        }
        cancelHandshakeTimer();
        resetRetryState();
        pending_.reset();
        connector_.reconnect();
    });
}

void EvTlsConnector::onTcpConnected(int connFd) {
    pending_ = std::make_shared<EvTlsConnection>(loop_, connFd, ctx_);
    pending_->setHandshakeCallback(
        [this](std::shared_ptr<EvTlsConnection> conn) {
            onHandshake(conn);
        });
    // Propagate close before/during handshake as a failure.
    pending_->setCloseCallback(
        [this](std::shared_ptr<EvTlsConnection> /*conn*/) {
            cancelHandshakeTimer();
            pending_.reset();
            handleFailure();
        });
    if (!serverName_.empty()) {
        pending_->setServerName(serverName_, verifyHostname_);
    }
    pending_->start(EvTlsConnection::kClient);
    armHandshakeTimer();
}

void EvTlsConnector::onTcpFailed() {
    handleFailure();
}

void EvTlsConnector::onHandshake(std::shared_ptr<EvTlsConnection> conn) {
    // Handshake succeeded — cancel timeout and clear the interim close callback.
    cancelHandshakeTimer();
    // Clear the close callback set during handshake to avoid double-firing
    // the failedCb_ on subsequent normal close events; the application will
    // set its own close callback after receiving the connection.
    conn->setCloseCallback(EvTlsConnection::CloseCallback());
    pending_.reset();
    resetRetryState();
    if (connectedCb_) {
        connectedCb_(conn);
    }
}

// ---------------------------------------------------------------------------
// reconnect policy helpers
// ---------------------------------------------------------------------------

void EvTlsConnector::handleFailure() {
    if (!hasPolicy_ || policy_.maxRetries == 0) {
        if (failedCb_) {
            failedCb_();
        }
        return;
    }

    if (policy_.maxRetries > 0 && retryCount_ >= policy_.maxRetries) {
        resetRetryState();
        if (failedCb_) {
            failedCb_();
        }
        return;
    }

    scheduleRetry();
}

void EvTlsConnector::scheduleRetry() {
    double delay = currentDelay_;

    ++retryCount_;
    if (policy_.exponential) {
        currentDelay_ = std::min(currentDelay_ * 2.0, policy_.maxDelaySec);
    }

    ::fprintf(stderr,
              "EvTlsConnector: retry %d/%s in %.1fs\n",
              retryCount_,
              policy_.maxRetries < 0 ? "inf" : std::to_string(policy_.maxRetries).c_str(),
              delay);

    retryTimer_ = loop_->runAfter(delay, [this]() {
        retryTimer_ = EvTimerId();
        // Guard: user may have called stop() or reconnect() already.
        if (pending_) {
            return;
        }
        connector_.reconnect();
    });
}

void EvTlsConnector::resetRetryState() {
    retryCount_   = 0;
    currentDelay_ = hasPolicy_ ? policy_.initialDelaySec : 0.0;
}

// ---------------------------------------------------------------------------
// handshake timeout helpers
// ---------------------------------------------------------------------------

void EvTlsConnector::armHandshakeTimer() {
    if (handshakeTimeoutSec_ <= 0.0) {
        return;
    }
    handshakeTimer_ = loop_->runAfter(handshakeTimeoutSec_, [this]() {
        onHandshakeTimeout();
    });
}

void EvTlsConnector::cancelHandshakeTimer() {
    if (handshakeTimer_.isValid()) {
        loop_->cancelTimer(handshakeTimer_);
        handshakeTimer_ = EvTimerId();
    }
}

void EvTlsConnector::onHandshakeTimeout() {
    if (!pending_) {
        return;
    }
    handshakeTimer_ = EvTimerId();   // already fired; mark invalid
    ::fprintf(stderr,
              "EvTlsConnector: TLS handshake timed out after %.1fs\n",
              handshakeTimeoutSec_);
    // forceClose() triggers the close callback installed in onTcpConnected(),
    // which in turn calls cancelHandshakeTimer() (now a no-op), pending_.reset(),
    // and handleFailure() — the standard failure path.
    pending_->forceClose();
}

}  // namespace tls
}  // namespace cppev
