#include <ev_timer_id.h>
#include <ev_event_loop.h>
#include <ev_timestamp.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

namespace {

// ---------------------------------------------------------------------------
// Pure public-API tests (no loop required)
// ---------------------------------------------------------------------------

TEST(EvTimerIdTest, DefaultIsInvalid) {
    cppev::EvTimerId id;
    EXPECT_FALSE(id.isValid());
}

TEST(EvTimerIdTest, TwoDefaultsAreEqual) {
    cppev::EvTimerId a;
    cppev::EvTimerId b;
    EXPECT_EQ(a, b);
}

TEST(EvTimerIdTest, DefaultNotGreaterThanDefault) {
    cppev::EvTimerId a;
    cppev::EvTimerId b;
    EXPECT_FALSE(a < b);
    EXPECT_FALSE(b < a);
}

// ---------------------------------------------------------------------------
// Fixture: a background event loop
// ---------------------------------------------------------------------------

class TimerIdLoopTest : public ::testing::Test {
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
            loop.loop();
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

    // Blocks until cb is executed inside the loop, or timeout expires.
    void waitForLoop(std::function<void()> cb,
                     std::chrono::milliseconds timeout = std::chrono::milliseconds(2000)) {
        std::promise<void> done;
        std::future<void> f = done.get_future();
        loop_->runInLoop([&cb, &done]() {
            cb();
            done.set_value();
        });
        f.wait_for(timeout);
    }

    cppev::EvEventLoop* loop_ {nullptr};
    std::thread loopThread_;
};

TEST_F(TimerIdLoopTest, ValidIdFromRunAfter) {
    cppev::EvTimerId id;
    waitForLoop([this, &id]() {
        id = loop_->runAfter(10.0, []() {});
    });
    EXPECT_TRUE(id.isValid());
    loop_->cancelTimer(id);
}

TEST_F(TimerIdLoopTest, TwoDistinctTimerIdsNotEqual) {
    cppev::EvTimerId id1;
    cppev::EvTimerId id2;
    waitForLoop([this, &id1, &id2]() {
        id1 = loop_->runAfter(10.0, []() {});
        id2 = loop_->runAfter(10.0, []() {});
    });
    EXPECT_NE(id1, id2);
    loop_->cancelTimer(id1);
    loop_->cancelTimer(id2);
}

TEST_F(TimerIdLoopTest, CancelledTimerDoesNotFire) {
    std::atomic<int> count(0);
    cppev::EvTimerId id;
    waitForLoop([this, &id, &count]() {
        id = loop_->runAfter(0.05, [&count]() { ++count; });
        loop_->cancelTimer(id);
    });

    // Wait past the would-be fire time.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(count.load(), 0);
}

TEST_F(TimerIdLoopTest, TimerIdOrderingTransitive) {
    cppev::EvTimerId id1;
    cppev::EvTimerId id2;
    cppev::EvTimerId id3;
    waitForLoop([this, &id1, &id2, &id3]() {
        id1 = loop_->runAfter(10.0, []() {});
        id2 = loop_->runAfter(10.0, []() {});
        id3 = loop_->runAfter(10.0, []() {});
    });
    // ids are issued in ascending sequence order
    if (id1 < id2 && id2 < id3) {
        EXPECT_TRUE(id1 < id3);
    }
    loop_->cancelTimer(id1);
    loop_->cancelTimer(id2);
    loop_->cancelTimer(id3);
}

}  // namespace
