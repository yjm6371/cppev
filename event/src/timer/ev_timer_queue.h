#pragma once

#include "ev_timer.h"
#include "../../include/ev_timer_id.h"
#include "../../include/ev_timestamp.h"

#include <atomic>
#include <functional>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

namespace cppev {

class EvChannel;
class EvEventLoop;

// Manages all active timers for one EventLoop using a timerfd (Linux).
//
// Design:
//  - A single timerfd is always armed for the nearest expiry.
//  - Timers are stored in a std::set keyed by (expiry, sequence) so that
//    multiple timers with identical expiry times compare unambiguously.
//  - A parallel timerMap_ (sequence -> EvTimer*) enables O(1) cancel.
//  - All mutations happen in the loop thread; cross-thread calls must
//    go through loop_->runInLoop().
class EvTimerQueue {
public:
    explicit EvTimerQueue(EvEventLoop* loop);
    ~EvTimerQueue();

    // These methods are thread-safe; they schedule work via runInLoop.
    EvTimerId addTimer(EvTimestamp expiry, double interval,
                       std::function<void()> cb);
    void cancelTimer(EvTimerId id);

    // Returns the milliseconds until the next timer fires, or -1 if empty.
    // Called by EvEventLoop to compute epoll_wait timeout.
    int nextTimeoutMs() const;

private:
    // Key is (expiry, sequence) — no raw pointer in the set key.
    using Entry    = std::pair<EvTimestamp, int64_t>;
    using TimerSet = std::set<Entry>;

    // Called in loop thread by addTimer / cancelTimer.
    void addTimerInLoop(EvTimer* timer);
    void cancelTimerInLoop(EvTimerId id);

    // Called when timerfd becomes readable (one or more timers have expired).
    void handleRead();

    // Arms timerfd for the earliest expiry in timers_.
    void resetTimerfd(EvTimestamp expiry);

    // Returns all timers whose expiry <= now and removes them from timers_.
    std::vector<Entry> getExpired(EvTimestamp now);

    // Re-inserts repeating timers and re-arms timerfd.
    void reset(const std::vector<Entry>& expired, EvTimestamp now);

    // Inserts a timer and returns true if it became the new earliest expiry.
    bool insertTimer(EvTimer* timer);

    EvEventLoop* loop_;
    const int    timerFd_;

    std::unique_ptr<EvChannel> timerChannel_;

    TimerSet                         timers_;
    std::unordered_map<int64_t, EvTimer*> timerMap_;  // sequence -> EvTimer*

    // Timers that have been cancelled while their callback is executing.
    std::set<int64_t> cancellingSequences_;
    bool              callingExpiredTimers_ {false};

    // Monotonically increasing sequence number for timer IDs.
    // Atomic so that addTimer() can be called from any thread without a lock.
    static std::atomic<int64_t> nextSequence_;
};

}  // namespace cppev
