#include "../include/ev_event_loop.h"
#include "../include/ev_channel.h"
#include "../include/ev_signal_handler.h"
#include "poller/ev_poller.h"
#include "timer/ev_timer_queue.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>

#include <pthread.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace cppev {

// Thread-local pointer so currentThreadLoop() works without any global map.
static __thread EvEventLoop* tLoopInThisThread = nullptr;

static int createEventfd() {
    int fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (fd < 0) {
        ::perror("eventfd");
        ::abort();
    }
    return fd;
}

// ---------------------------------------------------------------------------
// PIMPL implementation struct — never visible outside this translation unit
// ---------------------------------------------------------------------------

struct EvEventLoop::Impl {
    std::unique_ptr<EvPoller>     poller;
    std::unique_ptr<EvTimerQueue> timerQueue;

    std::atomic<bool> quit         {false};
    std::atomic<bool> looping      {false};
    std::atomic<bool> callingTasks {false};

    int                        wakeupFd {-1};
    std::unique_ptr<EvChannel> wakeupChannel;

    std::mutex                       tasksMutex;
    std::vector<EvEventLoop::Task>   pendingTasks;

    std::vector<EvChannel*> activeChannels;

    // Stored as unsigned long to avoid including <pthread.h> in the header.
    unsigned long threadId {0};

    EvEventLoop* owner {nullptr};
};

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

EvEventLoop::EvEventLoop()
    : impl_(new Impl())
{
    if (tLoopInThisThread != nullptr) {
        ::fprintf(stderr,
                  "EvEventLoop: another EvEventLoop already exists on thread %lu. "
                  "Only one EvEventLoop is allowed per thread.\n",
                  static_cast<unsigned long>(::pthread_self()));
        ::abort();
    }

    impl_->owner    = this;
    impl_->threadId = static_cast<unsigned long>(::pthread_self());
    tLoopInThisThread = this;

    impl_->poller     = EvPoller::createDefault(this);
    impl_->timerQueue = std::unique_ptr<EvTimerQueue>(new EvTimerQueue(this));

    impl_->wakeupFd = createEventfd();
    impl_->wakeupChannel.reset(new EvChannel(this, impl_->wakeupFd));
    impl_->wakeupChannel->setReadCallback(
        [this](EvTimestamp) {
            uint64_t one = 0;
            ssize_t n = ::read(impl_->wakeupFd, &one, sizeof one);
            if (n != sizeof one) {
                ::perror("EvEventLoop wakeup read");
            }
        });
    impl_->wakeupChannel->enableReading();
}

EvEventLoop::~EvEventLoop() {
    // Detach the global signal pipe channel from this loop before the poller
    // is torn down; otherwise the channel outlives the poller and ~EvChannel's
    // assertion fires at process exit.
    EvSignalHandler::detachLoop(this);

    impl_->wakeupChannel->disableAll();
    impl_->wakeupChannel->remove();
    ::close(impl_->wakeupFd);
    tLoopInThisThread = nullptr;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void EvEventLoop::loop() {
    assert(!impl_->looping);
    assertInLoopThread();
    impl_->looping = true;
    impl_->quit    = false;

    while (!impl_->quit) {
        impl_->activeChannels.clear();
        impl_->poller->poll(impl_->timerQueue->nextTimeoutMs(),
                            &impl_->activeChannels);

        for (size_t i = 0; i < impl_->activeChannels.size(); ++i) {
            impl_->activeChannels[i]->handleEvent(EvTimestamp::now());
        }

        doPendingTasks();
    }

    impl_->looping = false;
}

void EvEventLoop::quit() {
    impl_->quit = true;
    if (!isInLoopThread()) {
        wakeup();
    }
}

void EvEventLoop::runInLoop(Task cb) {
    if (isInLoopThread()) {
        cb();
    } else {
        queueInLoop(std::move(cb));
    }
}

void EvEventLoop::queueInLoop(Task cb) {
    {
        std::lock_guard<std::mutex> lock(impl_->tasksMutex);
        impl_->pendingTasks.push_back(std::move(cb));
    }
    // Wake up epoll_wait in three cases:
    //   1. Called from another thread — epoll_wait is blocking and must be
    //      interrupted so the task runs promptly.
    //   2. Called while doPendingTasks() is executing — new tasks added during
    //      a task callback must not wait until the *next* poll cycle.
    //   3. Loop has not started yet (looping == false) — the task sits in the
    //      queue and loop() is about to enter epoll_wait(-1) with no timer;
    //      without a wakeup it would block indefinitely until an I/O event
    //      arrives from somewhere else.
    if (!isInLoopThread() || impl_->callingTasks || !impl_->looping) {
        wakeup();
    }
}

EvTimerId EvEventLoop::runAt(EvTimestamp time, Task cb) {
    return impl_->timerQueue->addTimer(time, 0.0, std::move(cb));
}

EvTimerId EvEventLoop::runAfter(double delaySeconds, Task cb) {
    return impl_->timerQueue->addTimer(
        EvTimestamp::fromNowSeconds(delaySeconds), 0.0, std::move(cb));
}

EvTimerId EvEventLoop::runEvery(double intervalSeconds, Task cb) {
    return impl_->timerQueue->addTimer(
        EvTimestamp::fromNowSeconds(intervalSeconds),
        intervalSeconds, std::move(cb));
}

void EvEventLoop::cancelTimer(EvTimerId id) {
    impl_->timerQueue->cancelTimer(id);
}

bool EvEventLoop::isInLoopThread() const {
    return impl_->threadId ==
           static_cast<unsigned long>(::pthread_self());
}

void EvEventLoop::assertInLoopThread() const {
    if (!isInLoopThread()) {
        ::fprintf(stderr,
                  "EvEventLoop::assertInLoopThread failed: "
                  "loop was constructed on thread %lu, "
                  "but the current thread is %lu.\n"
                  "Hint: EvEventLoop must be constructed and used on the same thread.\n"
                  "      To run a loop on a dedicated thread, use EvEventLoopThread.\n",
                  impl_->threadId,
                  static_cast<unsigned long>(::pthread_self()));
        ::abort();
    }
}

void EvEventLoop::wakeup() {
    uint64_t one = 1;
    ssize_t  n   = ::write(impl_->wakeupFd, &one, sizeof one);
    if (n != sizeof one) {
        ::perror("EvEventLoop::wakeup write");
    }
}

EvEventLoop* EvEventLoop::currentThreadLoop() {
    return tLoopInThisThread;
}

// ---------------------------------------------------------------------------
// Internal channel management (accessible only to EvChannel via friend)
// ---------------------------------------------------------------------------

void EvEventLoop::updateChannel(EvChannel* channel) {
    assertInLoopThread();
    impl_->poller->updateChannel(channel);
}

void EvEventLoop::removeChannel(EvChannel* channel) {
    assertInLoopThread();
    impl_->poller->removeChannel(channel);
}

bool EvEventLoop::hasChannel(EvChannel* channel) const {
    assertInLoopThread();
    return impl_->poller->hasChannel(channel);
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void EvEventLoop::doPendingTasks() {
    std::vector<Task> tasks;
    impl_->callingTasks = true;
    {
        std::lock_guard<std::mutex> lock(impl_->tasksMutex);
        tasks.swap(impl_->pendingTasks);
    }
    for (size_t i = 0; i < tasks.size(); ++i) {
        tasks[i]();
    }
    impl_->callingTasks = false;
}

}  // namespace cppev
