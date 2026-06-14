// ev_timer_id.h — opaque handle returned by EvEventLoop timer registration
#pragma once

#include <cstdint>

namespace cppev {

// Users hold EvTimerId only to pass it to EvEventLoop::cancelTimer().
// The internal sequence number is not part of the public contract.
class EvTimerId {
public:
    EvTimerId() : sequence_(-1) {}

    bool isValid() const { return sequence_ >= 0; }

    bool operator==(const EvTimerId& rhs) const { return sequence_ == rhs.sequence_; }
    bool operator!=(const EvTimerId& rhs) const { return sequence_ != rhs.sequence_; }
    bool operator<(const EvTimerId& rhs)  const { return sequence_ <  rhs.sequence_; }

private:
    // Only the timer queue needs to construct or inspect the sequence number.
    friend class EvTimerQueue;

    explicit EvTimerId(int64_t seq) : sequence_(seq) {}
    int64_t sequence() const { return sequence_; }

    int64_t sequence_;
};

}  // namespace cppev
