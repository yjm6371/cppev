#include "../include/ev_timestamp.h"

#include <cstdio>

namespace cppev {

EvTimestamp EvTimestamp::now() {
    return EvTimestamp(Clock::now());
}

EvTimestamp EvTimestamp::invalid() {
    return EvTimestamp(TimePoint{});
}

EvTimestamp EvTimestamp::fromNowSeconds(double seconds) {
    using namespace std::chrono;
    auto dur = duration_cast<Clock::duration>(duration<double>(seconds));
    return EvTimestamp(Clock::now() + dur);
}

EvTimestamp EvTimestamp::fromTimePoint(TimePoint base, double seconds) {
    using namespace std::chrono;
    auto dur = duration_cast<Clock::duration>(duration<double>(seconds));
    return EvTimestamp(base + dur);
}

bool EvTimestamp::isValid() const {
    return tp_ != TimePoint{};
}

double EvTimestamp::secondsSinceEpoch() const {
    using namespace std::chrono;
    return duration_cast<duration<double>>(tp_.time_since_epoch()).count();
}

std::string EvTimestamp::toString() const {
    if (!isValid()) {
        return "invalid";
    }
    double secs      = secondsSinceEpoch();
    long   wholeSecs = static_cast<long>(secs);
    long   microSecs = static_cast<long>((secs - wholeSecs) * 1000000);
    char   buf[64];
    ::snprintf(buf, sizeof buf, "%ld.%06ld", wholeSecs, microSecs);
    return buf;
}

bool EvTimestamp::operator<(const EvTimestamp& rhs)  const { return tp_ <  rhs.tp_; }
bool EvTimestamp::operator<=(const EvTimestamp& rhs) const { return tp_ <= rhs.tp_; }
bool EvTimestamp::operator>(const EvTimestamp& rhs)  const { return tp_ >  rhs.tp_; }
bool EvTimestamp::operator>=(const EvTimestamp& rhs) const { return tp_ >= rhs.tp_; }
bool EvTimestamp::operator==(const EvTimestamp& rhs) const { return tp_ == rhs.tp_; }
bool EvTimestamp::operator!=(const EvTimestamp& rhs) const { return tp_ != rhs.tp_; }

double operator-(const EvTimestamp& lhs, const EvTimestamp& rhs) {
    using namespace std::chrono;
    return duration_cast<duration<double>>(lhs.tp_ - rhs.tp_).count();
}

EvTimestamp operator+(const EvTimestamp& ts, double seconds) {
    return EvTimestamp::fromTimePoint(ts.tp_, seconds);
}

}  // namespace cppev
