#include <ev_event_loop.h>
#include <ev_timestamp.h>
#include <ev_timer_id.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Fixture: starts a background event loop; tears it down after each test.
// ---------------------------------------------------------------------------

class EvEventLoopTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::mutex mu;
        std::condition_variable cv;
        bool loopReady = false;

        loopThread_ = std::thread([this, &mu, &cv, &loopReady]() {
            cppev::EvEventLoop loop;
            {
                std::lock_guard<std::mutex> lk(mu);
                loop_ = &loop;
                loopReady = true;
            }
            cv.notify_one();
            // loop() blocks; when it returns the loop object goes out of scope
            // and is destroyed on this (loop) thread.
            loop.loop();
            // No lock needed: TearDown joins before accessing loop_.
            loop_ = nullptr;
        });

        std::unique_lock<std::mutex> lk(mu);
        cv.wait_for(lk, std::chrono::seconds(5), [&loopReady]() { return loopReady; });
        ASSERT_TRUE(loopReady);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    void TearDown() override {
        if (loop_) {
            loop_->quit();
        }
        if (loopThread_.joinable()) {
            loopThread_.join();
        }
    }

    // Runs cb in the loop thread and blocks until it completes (or timeout).
    void runSync(std::function<void()> cb,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds(2000)) {
        std::promise<void> done;
        std::future<void> f = done.get_future();
        loop_->runInLoop([&cb, &done]() {
            cb();
            done.set_value();
        });
        ASSERT_EQ(f.wait_for(timeout), std::future_status::ready);
    }

    cppev::EvEventLoop* loop_ {nullptr};
    std::thread loopThread_;
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST_F(EvEventLoopTest, IsInLoopThreadFalseFromOtherThread) {
    EXPECT_FALSE(loop_->isInLoopThread());
}

TEST_F(EvEventLoopTest, IsInLoopThreadTrueInsideLoop) {
    bool result = false;
    runSync([this, &result]() {
        result = loop_->isInLoopThread();
    });
    EXPECT_TRUE(result);
}

TEST_F(EvEventLoopTest, QuitStopsLoop) {
    // TearDown calls quit() and join(); if loop() doesn't return the test hangs.
    // Reaching TearDown without timeout IS the verification.
    SUCCEED();
}

TEST_F(EvEventLoopTest, RunInLoopExecutesCb) {
    std::atomic<bool> executed(false);
    std::promise<void> done;
    std::future<void> f = done.get_future();

    loop_->runInLoop([&executed, &done]() {
        executed.store(true);
        done.set_value();
    });

    ASSERT_EQ(f.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_TRUE(executed.load());
}

TEST_F(EvEventLoopTest, QueueInLoopExecutesCb) {
    std::atomic<bool> executed(false);
    std::promise<void> done;
    std::future<void> f = done.get_future();

    loop_->queueInLoop([&executed, &done]() {
        executed.store(true);
        done.set_value();
    });

    ASSERT_EQ(f.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_TRUE(executed.load());
}

TEST_F(EvEventLoopTest, RunAfterFiresOnce) {
    std::atomic<int> count(0);
    std::promise<void> done;
    std::future<void> f = done.get_future();

    loop_->runAfter(0.05, [&count, &done]() {
        ++count;
        done.set_value();
    });

    ASSERT_EQ(f.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
    // Wait a bit more to ensure it doesn't fire again.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT_EQ(count.load(), 1);
}

TEST_F(EvEventLoopTest, RunAtFiresOnce) {
    std::atomic<int> count(0);
    std::promise<void> done;
    std::future<void> f = done.get_future();

    cppev::EvTimestamp fireAt = cppev::EvTimestamp::fromNowSeconds(0.05);
    loop_->runAt(fireAt, [&count, &done]() {
        ++count;
        done.set_value();
    });

    ASSERT_EQ(f.wait_for(std::chrono::milliseconds(500)), std::future_status::ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT_EQ(count.load(), 1);
}

TEST_F(EvEventLoopTest, RunEveryFiresMultiple) {
    std::atomic<int> count(0);
    cppev::EvTimerId id;

    // Register the repeating timer from within the loop thread to capture the id.
    std::promise<void> timerRegistered;
    std::future<void> regFuture = timerRegistered.get_future();
    loop_->runInLoop([this, &id, &count, &timerRegistered]() {
        id = loop_->runEvery(0.04, [&count]() { ++count; });
        timerRegistered.set_value();
    });
    ASSERT_EQ(regFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);

    // Let it fire several times.
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    loop_->cancelTimer(id);

    EXPECT_GE(count.load(), 2);
}

TEST_F(EvEventLoopTest, CancelTimerPreventsExecution) {
    std::atomic<int> count(0);

    cppev::EvTimerId id;
    std::promise<void> registered;
    std::future<void> regFuture = registered.get_future();
    loop_->runInLoop([this, &id, &count, &registered]() {
        id = loop_->runAfter(0.1, [&count]() { ++count; });
        loop_->cancelTimer(id);
        registered.set_value();
    });
    ASSERT_EQ(regFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    EXPECT_EQ(count.load(), 0);
}

TEST_F(EvEventLoopTest, RunAfterReturnsValidId) {
    cppev::EvTimerId id;
    runSync([this, &id]() {
        id = loop_->runAfter(10.0, []() {});
    });
    EXPECT_TRUE(id.isValid());
    loop_->cancelTimer(id);
}

TEST_F(EvEventLoopTest, WakeupDoesNotBlock) {
    // Calling wakeup() from outside the loop thread must not deadlock or crash.
    loop_->wakeup();
    SUCCEED();
}

TEST_F(EvEventLoopTest, MultipleRunInLoopOrdering) {
    std::vector<int> order;
    std::mutex mu;
    std::promise<void> done;
    std::future<void> f = done.get_future();

    for (int i = 0; i < 5; ++i) {
        loop_->runInLoop([i, &order, &mu, &done, &f]() {
            {
                std::lock_guard<std::mutex> lk(mu);
                order.push_back(i);
            }
            if (i == 4) {
                done.set_value();
            }
        });
    }

    ASSERT_EQ(f.wait_for(std::chrono::seconds(2)), std::future_status::ready);

    std::lock_guard<std::mutex> lk(mu);
    ASSERT_EQ(order.size(), static_cast<size_t>(5));
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(order[static_cast<size_t>(i)], i);
    }
}

TEST_F(EvEventLoopTest, CurrentThreadLoopNullOnMainThread) {
    EXPECT_EQ(cppev::EvEventLoop::currentThreadLoop(), nullptr);
}

TEST_F(EvEventLoopTest, CurrentThreadLoopValidInsideLoop) {
    cppev::EvEventLoop* ptr = nullptr;
    runSync([&ptr]() {
        ptr = cppev::EvEventLoop::currentThreadLoop();
    });
    EXPECT_NE(ptr, nullptr);
}

}  // namespace
