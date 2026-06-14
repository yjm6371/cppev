#include "../include/ev_event_loop_pool.h"
#include "../include/ev_event_loop.h"
#include "ev_event_loop_thread.h"

#include <cassert>
#include <string>
#include <vector>
#include <memory>

namespace cppev {

// ---------------------------------------------------------------------------
// PIMPL implementation struct
// ---------------------------------------------------------------------------

struct EvEventLoopPool::Impl {
    EvEventLoop* baseLoop  {nullptr};
    std::string  name;
    int          threadNum {0};
    bool         started   {false};
    int          next      {0};

    std::vector<std::unique_ptr<EvEventLoopThread>> threads;
    std::vector<EvEventLoop*>                       loops;
};

// ---------------------------------------------------------------------------
// EvEventLoopPool
// ---------------------------------------------------------------------------

EvEventLoopPool::EvEventLoopPool(EvEventLoop* baseLoop,
                                  const std::string& name)
    : impl_(new Impl())
{
    impl_->baseLoop = baseLoop;
    impl_->name     = name;
}

EvEventLoopPool::~EvEventLoopPool() {}

void EvEventLoopPool::setThreadNum(int num) {
    impl_->threadNum = num;
}

void EvEventLoopPool::start(InitCallback initCb) {
    assert(!impl_->started);
    impl_->baseLoop->assertInLoopThread();
    impl_->started = true;

    for (int i = 0; i < impl_->threadNum; ++i) {
        std::string tname = impl_->name + std::to_string(i);
        EvEventLoopThread* t = new EvEventLoopThread(initCb, tname);
        impl_->threads.push_back(std::unique_ptr<EvEventLoopThread>(t));
        impl_->loops.push_back(t->startLoop());
    }

    if (impl_->threadNum == 0 && initCb) {
        initCb(impl_->baseLoop);
    }
}

EvEventLoop* EvEventLoopPool::getNextLoop() {
    impl_->baseLoop->assertInLoopThread();
    assert(impl_->started);

    if (impl_->loops.empty()) {
        return impl_->baseLoop;
    }

    EvEventLoop* loop = impl_->loops[static_cast<size_t>(impl_->next)];
    // Wrap around to avoid starving later entries.
    if (++impl_->next >= static_cast<int>(impl_->loops.size())) {
        impl_->next = 0;
    }
    return loop;
}

EvEventLoop* EvEventLoopPool::getLoopForHash(size_t hashCode) {
    impl_->baseLoop->assertInLoopThread();
    assert(impl_->started);

    if (impl_->loops.empty()) {
        return impl_->baseLoop;
    }
    return impl_->loops[hashCode % impl_->loops.size()];
}

std::vector<EvEventLoop*> EvEventLoopPool::getAllLoops() {
    impl_->baseLoop->assertInLoopThread();
    assert(impl_->started);

    if (impl_->loops.empty()) {
        return std::vector<EvEventLoop*>(1, impl_->baseLoop);
    }
    return impl_->loops;
}

bool EvEventLoopPool::started() const {
    return impl_->started;
}

int EvEventLoopPool::threadNum() const {
    return impl_->threadNum;
}

const std::string& EvEventLoopPool::name() const {
    return impl_->name;
}

}  // namespace cppev
