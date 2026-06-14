#include "ev_epoll_poller.h"
#include "../../include/ev_channel.h"

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <sys/epoll.h>
#include <unistd.h>

namespace cppev {

// Channel index_ sentinel values
static const int kNew     = -1;
static const int kAdded   =  1;
static const int kDeleted =  2;

EvEpollPoller::EvEpollPoller(EvEventLoop* loop)
    : EvPoller(loop)
    , epollFd_(::epoll_create1(EPOLL_CLOEXEC))
    , events_(kInitEventListSize)
{
    if (epollFd_ < 0) {
        ::perror("epoll_create1");
        ::abort();
    }
}

EvEpollPoller::~EvEpollPoller() {
    ::close(epollFd_);
}

EvTimestamp EvEpollPoller::poll(int timeoutMs, ChannelList* activeChannels) {
    int numEvents = ::epoll_wait(epollFd_,
                                 events_.data(),
                                 static_cast<int>(events_.size()),
                                 timeoutMs);
    EvTimestamp now = EvTimestamp::now();

    if (numEvents > 0) {
        fillActiveChannels(numEvents, activeChannels);
        // Double the event buffer if it was fully used to avoid missing events.
        if (static_cast<size_t>(numEvents) == events_.size()) {
            events_.resize(events_.size() * 2);
        }
    } else if (numEvents < 0 && errno != EINTR) {
        ::perror("epoll_wait");
    }

    return now;
}

void EvEpollPoller::fillActiveChannels(int numEvents,
                                       ChannelList* activeChannels) const {
    for (int i = 0; i < numEvents; ++i) {
        EvChannel* ch = static_cast<EvChannel*>(events_[i].data.ptr);
        ch->setRevents(events_[i].events);
        activeChannels->push_back(ch);
    }
}

void EvEpollPoller::updateChannel(EvChannel* channel) {
    const int idx = channel->index();

    if (idx == kNew || idx == kDeleted) {
        if (idx == kNew) {
            // Brand new channel: register in our map.
            assert(channels_.find(channel->fd()) == channels_.end());
            channels_[channel->fd()] = channel;
        } else {
            // Previously deleted: fd must still be in map.
            assert(channels_.find(channel->fd()) != channels_.end());
            assert(channels_[channel->fd()] == channel);
        }
        channel->setIndex(kAdded);
        update(EPOLL_CTL_ADD, channel);
    } else {
        // Channel is already watched.
        assert(channels_.find(channel->fd()) != channels_.end());
        assert(channels_[channel->fd()] == channel);
        assert(idx == kAdded);

        if (channel->isNoneEvent()) {
            // No events of interest: remove from epoll but keep in map.
            update(EPOLL_CTL_DEL, channel);
            channel->setIndex(kDeleted);
        } else {
            update(EPOLL_CTL_MOD, channel);
        }
    }
}

void EvEpollPoller::removeChannel(EvChannel* channel) {
    assert(channels_.find(channel->fd()) != channels_.end());
    assert(channels_[channel->fd()] == channel);
    assert(channel->isNoneEvent());

    int idx = channel->index();
    assert(idx == kAdded || idx == kDeleted);

    channels_.erase(channel->fd());

    if (idx == kAdded) {
        update(EPOLL_CTL_DEL, channel);
    }
    channel->setIndex(kNew);
}

void EvEpollPoller::update(int operation, EvChannel* channel) {
    epoll_event ev;
    ::memset(&ev, 0, sizeof ev);
    ev.events   = channel->events();
    ev.data.ptr = channel;

    if (::epoll_ctl(epollFd_, operation, channel->fd(), &ev) < 0) {
        ::fprintf(stderr, "epoll_ctl op=%d fd=%d: %s\n",
                  operation, channel->fd(), ::strerror(errno));
        if (operation != EPOLL_CTL_DEL) {
            ::abort();
        }
    }
}

}  // namespace cppev
