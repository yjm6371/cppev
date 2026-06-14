#include "ev_poller.h"
#include "../../include/ev_channel.h"

#ifdef CPPEV_PLATFORM_LINUX
#include "ev_epoll_poller.h"
#endif

#include <cassert>

namespace cppev {

bool EvPoller::hasChannel(EvChannel* channel) const {
    ChannelMap::const_iterator it = channels_.find(channel->fd());
    return it != channels_.end() && it->second == channel;
}

std::unique_ptr<EvPoller> EvPoller::createDefault(EvEventLoop* loop) {
#ifdef CPPEV_PLATFORM_LINUX
    return std::unique_ptr<EvPoller>(new EvEpollPoller(loop));
#else
    // Placeholder: add EvKqueuePoller for macOS, EvSelectPoller as fallback
    assert(false && "No poller backend available for this platform");
    return std::unique_ptr<EvPoller>();
#endif
}

}  // namespace cppev
