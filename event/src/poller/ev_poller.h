#pragma once

#include "../../include/ev_timestamp.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace cppev {

class EvChannel;
class EvEventLoop;

// Abstract base class for I/O multiplexing backends.
// Concrete implementations: EvEpollPoller (Linux), EvKqueuePoller (macOS), etc.
class EvPoller {
public:
    using ChannelList = std::vector<EvChannel*>;
    using ChannelMap  = std::unordered_map<int, EvChannel*>;

    explicit EvPoller(EvEventLoop* loop) : loop_(loop) {}
    virtual ~EvPoller() {}

    // Polls for I/O events. Blocks up to timeoutMs milliseconds (-1 = infinite).
    // Fills activeChannels with channels that have pending events.
    // Returns the timestamp at which poll returned.
    virtual EvTimestamp poll(int timeoutMs, ChannelList* activeChannels) = 0;

    // Registers or updates a channel's event interest mask in the backend.
    // Must be called in the loop thread.
    virtual void updateChannel(EvChannel* channel) = 0;

    // Removes a channel from the backend entirely.
    // Must be called in the loop thread.
    virtual void removeChannel(EvChannel* channel) = 0;

    // Returns true if channel is currently registered with this poller.
    virtual bool hasChannel(EvChannel* channel) const;

    // Factory: selects the best available backend for the current platform.
    // Linux  -> EvEpollPoller
    // Others -> extend here when adding kqueue / IOCP support
    static std::unique_ptr<EvPoller> createDefault(EvEventLoop* loop);

protected:
    EvEventLoop* loop_;
    ChannelMap   channels_;   // fd -> EvChannel*, owned by callers
};

}  // namespace cppev
