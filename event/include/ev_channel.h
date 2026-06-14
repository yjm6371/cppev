// ev_channel.h — I/O event handle: binds a file descriptor to callbacks
#pragma once

#include "ev_timestamp.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace cppev {

class EvEventLoop;

class EvChannel {
public:
    using EventCallback     = std::function<void()>;
    using ReadEventCallback = std::function<void(EvTimestamp)>;

    EvChannel(EvEventLoop* loop, int fd);
    ~EvChannel();

    EvChannel(const EvChannel&)            = delete;
    EvChannel& operator=(const EvChannel&) = delete;

    // -- Callback registration ---------------------------------------------------
    void setReadCallback(ReadEventCallback cb)  { readCb_  = std::move(cb); }
    void setWriteCallback(EventCallback cb)     { writeCb_ = std::move(cb); }
    void setCloseCallback(EventCallback cb)     { closeCb_ = std::move(cb); }
    void setErrorCallback(EventCallback cb)     { errorCb_ = std::move(cb); }

    // -- Event interest control (call in loop thread) ----------------------------
    void enableReading();
    void disableReading();
    // NOTE: Only applicable to fds that support EPOLLOUT (sockets, pipe write-end,
    // eventfd, etc.). Calling this on a pipe read-end has no effect because the
    // kernel never raises EPOLLOUT on a read-only pipe end; the write callback
    // will never fire.
    void enableWriting();
    void disableWriting();
    void disableAll();

    // Deregisters from the poller and marks the channel ready for destruction.
    // Must be called after disableAll(), in the loop thread.
    void remove();

    // -- State queries -----------------------------------------------------------
    bool isReading()   const { return (events_ & kReadEvent)  != 0; }
    bool isWriting()   const { return (events_ & kWriteEvent) != 0; }
    bool isNoneEvent() const { return events_ == kNoneEvent;  }

    int          fd()        const { return fd_;   }
    EvEventLoop* ownerLoop() const { return loop_; }

    // THREAD CONSTRAINT: tie() must be called before the channel is registered
    // with the poller (i.e. before enableReading() / enableWriting()). Once the
    // channel is active, tie_ and tied_ are read exclusively on the loop thread
    // by handleEvent(); calling tie() from another thread after registration is
    // a data race (undefined behaviour).
    void tie(const std::shared_ptr<void>& obj);

private:
    // Only the poller backend and the event loop need to reach into these.
    friend class EvPoller;
    friend class EvEpollPoller;
    friend class EvEventLoop;

    // Raw event bitmask constants shared with the poller backend.
    static constexpr uint32_t kNoneEvent  = 0;
    static constexpr uint32_t kReadEvent  = 0x01;   // EPOLLIN  / POLLIN
    static constexpr uint32_t kWriteEvent = 0x04;   // EPOLLOUT / POLLOUT

    uint32_t events()  const { return events_;  }
    uint32_t revents() const { return revents_; }
    void     setRevents(uint32_t revt) { revents_ = revt; }

    // index_ is reused by the epoll backend to track add/mod/del state.
    int  index()           const { return index_; }
    void setIndex(int idx)       { index_ = idx;  }

    // Dispatches the pending revents to the registered callbacks.
    void handleEvent(EvTimestamp receiveTime);

    void update();
    void handleEventWithGuard(EvTimestamp receiveTime);

    EvEventLoop* loop_;
    const int    fd_;
    uint32_t     events_  {kNoneEvent};
    uint32_t     revents_ {kNoneEvent};
    int          index_   {-1};

    std::weak_ptr<void> tie_;
    bool                tied_ {false};

    // alive_ is set to false when the channel is destroyed mid-dispatch.
    // handleEventWithGuard() holds a weak_ptr copy so it can detect this
    // and stop dispatching further events after a callback destroys *this.
    std::shared_ptr<bool> alive_;

    ReadEventCallback readCb_;
    EventCallback     writeCb_;
    EventCallback     closeCb_;
    EventCallback     errorCb_;
};

}  // namespace cppev
