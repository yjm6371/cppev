#pragma once

#include "ev_poller.h"

#include <vector>

struct epoll_event;  // forward declaration to avoid including sys/epoll.h here

namespace cppev {

// Linux epoll-based I/O multiplexing backend.
//
// Channel::index_ is reused to track the registration state of each fd:
//   kNew     (-1)  not yet added to epoll
//   kAdded   ( 1)  currently watched by epoll
//   kDeleted ( 2)  removed from epoll but channel still alive
class EvEpollPoller : public EvPoller {
public:
    static const int kInitEventListSize = 16;

    explicit EvEpollPoller(EvEventLoop* loop);
    ~EvEpollPoller();

    EvTimestamp poll(int timeoutMs, ChannelList* activeChannels) override;
    void updateChannel(EvChannel* channel) override;
    void removeChannel(EvChannel* channel) override;

private:
    // Translates the active epoll_event array into EvChannel pointers.
    void fillActiveChannels(int numEvents, ChannelList* activeChannels) const;

    // Calls epoll_ctl with the given operation and logs errors.
    void update(int operation, EvChannel* channel);

    int epollFd_;
    std::vector<epoll_event> events_;
};

}  // namespace cppev
