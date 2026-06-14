#include "../include/ev_channel.h"
#include "../include/ev_event_loop.h"

#include <cassert>
#include <cstdio>

#include <sys/epoll.h>

namespace cppev {

EvChannel::EvChannel(EvEventLoop* loop, int fd)
    : loop_(loop)
    , fd_(fd)
    , events_(kNoneEvent)
    , revents_(kNoneEvent)
    , index_(-1)
    , tied_(false)
    , alive_(new bool(true))
{}

EvChannel::~EvChannel() {
    assert(events_ == kNoneEvent);   // caller must disableAll() before destruction
    *alive_ = false;
}

// ---------------------------------------------------------------------------
// Event interest control
// ---------------------------------------------------------------------------

void EvChannel::enableReading() {
    events_ |= kReadEvent;
    update();
}

void EvChannel::disableReading() {
    events_ &= ~kReadEvent;
    update();
}

void EvChannel::enableWriting() {
    events_ |= kWriteEvent;
    update();
}

void EvChannel::disableWriting() {
    events_ &= ~kWriteEvent;
    update();
}

void EvChannel::disableAll() {
    events_ = kNoneEvent;
    update();
}

void EvChannel::remove() {
    assert(isNoneEvent());
    loop_->removeChannel(this);
}

// ---------------------------------------------------------------------------
// Lifetime guard
// ---------------------------------------------------------------------------

void EvChannel::tie(const std::shared_ptr<void>& obj) {
    tie_  = obj;
    tied_ = true;
}

// ---------------------------------------------------------------------------
// Event dispatching
// ---------------------------------------------------------------------------

void EvChannel::handleEvent(EvTimestamp receiveTime) {
    if (tied_) {
        std::shared_ptr<void> guard = tie_.lock();
        if (guard) {
            handleEventWithGuard(receiveTime);
        }
        // If the owning object has been destroyed, silently drop the event.
    } else {
        handleEventWithGuard(receiveTime);
    }
}

void EvChannel::handleEventWithGuard(EvTimestamp receiveTime) {
    // Take a weak reference to the alive flag before dispatching any callback.
    // If a callback destroys this channel (e.g. EvTcpConnector::cleanup()
    // calls channel_.reset()), alive_ is set to false in the destructor and
    // the weak_ptr will fail to lock, letting us abort further dispatch.
    std::weak_ptr<bool> weakAlive = alive_;

    // Peer closed the connection (received FIN but we have not yet closed).
    if ((revents_ & EPOLLHUP) && !(revents_ & EPOLLIN)) {
        if (closeCb_) {
            closeCb_();
        }
        if (!weakAlive.lock()) { return; }
    }

    // Error condition (e.g. EPOLLERR).
    if (revents_ & (EPOLLERR)) {
        if (errorCb_) {
            errorCb_();
        }
        if (!weakAlive.lock()) { return; }
    }

    // Data available for reading, or peer half-closed.
    if (revents_ & (EPOLLIN | EPOLLPRI | EPOLLRDHUP)) {
        if (readCb_) {
            readCb_(receiveTime);
        }
        if (!weakAlive.lock()) { return; }
    }

    // Socket send buffer has space available.
    if (revents_ & EPOLLOUT) {
        if (writeCb_) {
            writeCb_();
        }
    }
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void EvChannel::update() {
    loop_->updateChannel(this);
}

}  // namespace cppev
