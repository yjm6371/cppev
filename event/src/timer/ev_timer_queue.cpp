#include "ev_timer_queue.h"
#include "../../include/ev_channel.h"
#include "../../include/ev_event_loop.h"

#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <sys/timerfd.h>
#include <unistd.h>

namespace cppev {

std::atomic<int64_t> EvTimerQueue::nextSequence_(0);

// ---------------------------------------------------------------------------
// timerfd helpers
// ---------------------------------------------------------------------------

static int createTimerfd() {
    int fd = ::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd < 0) {
        ::perror("timerfd_create");
        ::abort();
    }
    return fd;
}

// Converts an EvTimestamp into a timespec relative to now.
static struct timespec howMuchTimeFromNow(EvTimestamp when) {
    double seconds = when - EvTimestamp::now();
    if (seconds < 0.0001) {
        seconds = 0.0001;   // minimum 100us to avoid immediate re-arm loops
    }
    struct timespec ts;
    ts.tv_sec  = static_cast<time_t>(seconds);
    ts.tv_nsec = static_cast<long>((seconds - ts.tv_sec) * 1e9);
    return ts;
}

// ---------------------------------------------------------------------------
// EvTimerQueue
// ---------------------------------------------------------------------------

EvTimerQueue::EvTimerQueue(EvEventLoop* loop)
    : loop_(loop)
    , timerFd_(createTimerfd())
    , timerChannel_(new EvChannel(loop, timerFd_))
{
    timerChannel_->setReadCallback(
        [this](EvTimestamp ts) { (void)ts; handleRead(); });
    timerChannel_->enableReading();
}

EvTimerQueue::~EvTimerQueue() {
    timerChannel_->disableAll();
    timerChannel_->remove();
    ::close(timerFd_);
    for (std::unordered_map<int64_t, EvTimer*>::iterator it = timerMap_.begin();
         it != timerMap_.end(); ++it) {
        delete it->second;
    }
}

EvTimerId EvTimerQueue::addTimer(EvTimestamp expiry, double interval,
                                  std::function<void()> cb) {
    int64_t seq = nextSequence_.fetch_add(1, std::memory_order_relaxed);
    EvTimer* timer = new EvTimer(expiry, interval, cb, seq);
    // EvTimerQueue is a friend of EvTimerId so we can use the private constructor.
    EvTimerId id(seq);
    loop_->runInLoop([this, timer]() { addTimerInLoop(timer); });
    return id;
}

void EvTimerQueue::cancelTimer(EvTimerId id) {
    loop_->runInLoop([this, id]() { cancelTimerInLoop(id); });
}

int EvTimerQueue::nextTimeoutMs() const {
    if (timers_.empty()) {
        return -1;  // block indefinitely
    }
    double diff = timers_.begin()->first - EvTimestamp::now();
    if (diff <= 0.0) {
        return 0;   // already expired
    }
    int ms = static_cast<int>(diff * 1000.0);
    return ms > 0 ? ms : 1;
}

// ---------------------------------------------------------------------------
// Loop-thread internals
// ---------------------------------------------------------------------------

void EvTimerQueue::addTimerInLoop(EvTimer* timer) {
    bool earliestChanged = insertTimer(timer);
    if (earliestChanged) {
        resetTimerfd(timer->expiry);
    }
}

void EvTimerQueue::cancelTimerInLoop(EvTimerId id) {
    int64_t seq = id.sequence();

    // If we are inside handleRead (callbacks firing), defer actual removal
    // by recording the sequence; reset() will skip re-inserting it.
    if (callingExpiredTimers_) {
        cancellingSequences_.insert(seq);
        return;
    }

    std::unordered_map<int64_t, EvTimer*>::iterator mit = timerMap_.find(seq);
    if (mit == timerMap_.end()) {
        return;  // already expired or unknown id
    }
    EvTimer* timer = mit->second;
    timers_.erase(Entry(timer->expiry, seq));
    timerMap_.erase(mit);
    delete timer;
}

void EvTimerQueue::handleRead() {
    EvTimestamp now = EvTimestamp::now();

    // Must consume the timerfd to clear its readable state.
    uint64_t howmany = 0;
    ssize_t n = ::read(timerFd_, &howmany, sizeof howmany);
    if (n != sizeof howmany) {
        ::fprintf(stderr, "EvTimerQueue::handleRead reads %zd bytes\n", n);
    }

    std::vector<Entry> expired = getExpired(now);

    callingExpiredTimers_ = true;
    cancellingSequences_.clear();
    for (size_t i = 0; i < expired.size(); ++i) {
        int64_t seq = expired[i].second;
        // timerMap_ still holds the pointer during callback execution.
        std::unordered_map<int64_t, EvTimer*>::iterator mit = timerMap_.find(seq);
        if (mit != timerMap_.end()) {
            mit->second->cb();
        }
    }
    callingExpiredTimers_ = false;

    reset(expired, now);
}

void EvTimerQueue::resetTimerfd(EvTimestamp expiry) {
    struct itimerspec newValue;
    struct itimerspec oldValue;
    ::memset(&newValue, 0, sizeof newValue);
    ::memset(&oldValue, 0, sizeof oldValue);
    newValue.it_value = howMuchTimeFromNow(expiry);
    if (::timerfd_settime(timerFd_, 0, &newValue, &oldValue) < 0) {
        ::perror("timerfd_settime");
    }
}

// Returns all expired entries and removes them from timers_ only.
// timerMap_ entries remain so handleRead can resolve EvTimer* during callbacks.
std::vector<EvTimerQueue::Entry> EvTimerQueue::getExpired(EvTimestamp now) {
    std::vector<Entry> expired;
    // Sentinel: INT64_MAX ensures we include every entry with expiry <= now.
    Entry sentry(now, INT64_MAX);
    TimerSet::iterator end = timers_.upper_bound(sentry);
    for (TimerSet::iterator it = timers_.begin(); it != end; ++it) {
        expired.push_back(*it);
    }
    timers_.erase(timers_.begin(), end);
    return expired;
}

void EvTimerQueue::reset(const std::vector<Entry>& expired, EvTimestamp now) {
    for (size_t i = 0; i < expired.size(); ++i) {
        int64_t seq = expired[i].second;
        std::unordered_map<int64_t, EvTimer*>::iterator mit = timerMap_.find(seq);
        if (mit == timerMap_.end()) {
            continue;  // already removed by cancelTimerInLoop during callbacks
        }
        EvTimer* timer = mit->second;
        timerMap_.erase(mit);

        bool cancelled = cancellingSequences_.find(seq) !=
                         cancellingSequences_.end();
        if (timer->repeat && !cancelled) {
            timer->restart(now);
            insertTimer(timer);
        } else {
            delete timer;
        }
    }

    if (!timers_.empty()) {
        resetTimerfd(timers_.begin()->first);
    }
}

bool EvTimerQueue::insertTimer(EvTimer* timer) {
    bool earliestChanged = false;
    EvTimestamp when = timer->expiry;
    TimerSet::iterator it = timers_.begin();
    if (it == timers_.end() || when < it->first) {
        earliestChanged = true;
    }
    timers_.insert(Entry(when, timer->sequence));
    timerMap_[timer->sequence] = timer;
    return earliestChanged;
}

}  // namespace cppev
