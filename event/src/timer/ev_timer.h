#pragma once

#include "../../include/ev_timestamp.h"

#include <cstdint>
#include <functional>

namespace cppev {

// Internal representation of a single timer entry.
// Not part of the public API; EvTimerId is the external handle.
struct EvTimer {
    EvTimestamp           expiry;     // absolute time of next firing
    double                interval;  // repeat interval in seconds; 0 = one-shot
    bool                  repeat;
    std::function<void()> cb;
    int64_t               sequence;  // matches EvTimerId::sequence

    EvTimer(EvTimestamp exp, double intv, std::function<void()> callback, int64_t seq)
        : expiry(exp)
        , interval(intv)
        , repeat(intv > 0.0)
        , cb(callback)
        , sequence(seq)
    {}

    // Advance the expiry for the next repetition.
    void restart(EvTimestamp now) {
        if (repeat) {
            expiry = now + interval;
        } else {
            expiry = EvTimestamp::invalid();
        }
    }
};

}  // namespace cppev
