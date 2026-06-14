// ev_timestamp.h — monotonic timestamp (seconds since steady_clock epoch)
#pragma once

#include <chrono>
#include <string>

namespace cppev {

class EvTimestamp {
public:
    EvTimestamp() = default;

    // -- Factory methods --------------------------------------------------------

    // Returns a timestamp representing the current moment.
    static EvTimestamp now();

    // Returns an invalid (zero) timestamp.
    static EvTimestamp invalid();

    // Returns a timestamp that is `seconds` seconds from now.
    // `seconds` may be negative.
    static EvTimestamp fromNowSeconds(double seconds);

    // -- Queries ----------------------------------------------------------------

    bool   isValid()           const;
    double secondsSinceEpoch() const;
    std::string toString()     const;

    // -- Comparison operators ---------------------------------------------------
    bool operator<(const EvTimestamp& rhs)  const;
    bool operator<=(const EvTimestamp& rhs) const;
    bool operator>(const EvTimestamp& rhs)  const;
    bool operator>=(const EvTimestamp& rhs) const;
    bool operator==(const EvTimestamp& rhs) const;
    bool operator!=(const EvTimestamp& rhs) const;

    // Returns the difference in seconds (lhs - rhs).
    friend double operator-(const EvTimestamp& lhs, const EvTimestamp& rhs);

    // Returns a timestamp shifted by `seconds` from ts.
    friend EvTimestamp operator+(const EvTimestamp& ts, double seconds);

private:
    // The underlying chrono type is an implementation detail.
    // Internal consumers (EvTimerQueue, EvEpollPoller) access it via the
    // friend declarations below.
    using Clock     = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    explicit EvTimestamp(TimePoint tp) : tp_(tp) {}
    TimePoint timePoint() const { return tp_; }

    // Only internal timer/poller code needs the raw TimePoint.
    friend class EvTimerQueue;

    static EvTimestamp fromTimePoint(TimePoint base, double seconds);

    TimePoint tp_{};
};

}  // namespace cppev
