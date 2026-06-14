#include <ev_event_loop_pool.h>
#include <ev_event_loop.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Fixture: owns a base event loop running in a background thread.
// ---------------------------------------------------------------------------

class EvEventLoopPoolTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::mutex mu;
        std::condition_variable cv;
        bool loopReady = false;

        baseThread_ = std::thread([this, &mu, &cv, &loopReady]() {
            cppev::EvEventLoop loop;
            {
                std::lock_guard<std::mutex> lk(mu);
                baseLoop_ = &loop;
                loopReady = true;
            }
            cv.notify_one();
            loop.loop();
            baseLoop_ = nullptr;
        });

        std::unique_lock<std::mutex> lk(mu);
        cv.wait_for(lk, std::chrono::seconds(5), [&loopReady]() { return loopReady; });
        ASSERT_TRUE(loopReady);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    void TearDown() override {
        if (baseLoop_) {
            baseLoop_->quit();
        }
        if (baseThread_.joinable()) {
            baseThread_.join();
        }
    }

    // Executes cb synchronously on the base loop thread.
    void runSync(std::function<void()> cb,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
        std::promise<void> done;
        std::future<void> f = done.get_future();
        baseLoop_->runInLoop([&cb, &done]() {
            cb();
            done.set_value();
        });
        ASSERT_EQ(f.wait_for(timeout), std::future_status::ready);
    }

    cppev::EvEventLoop* baseLoop_ {nullptr};
    std::thread baseThread_;
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST_F(EvEventLoopPoolTest, InitialState) {
    // Pool construction (storing a pointer) is safe from any thread.
    cppev::EvEventLoopPool pool(baseLoop_, "test-pool");
    EXPECT_FALSE(pool.started());
    EXPECT_EQ(pool.threadNum(), 0);
    EXPECT_FALSE(pool.name().empty());
}

TEST_F(EvEventLoopPoolTest, SetThreadNum) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(4);
    EXPECT_EQ(pool.threadNum(), 4);
}

TEST_F(EvEventLoopPoolTest, NamePropagated) {
    cppev::EvEventLoopPool pool(baseLoop_, "my-pool");
    EXPECT_EQ(pool.name(), "my-pool");
}

TEST_F(EvEventLoopPoolTest, StartedAfterStart) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(0);
    // start() asserts loop thread.
    runSync([&pool]() { pool.start(); });
    EXPECT_TRUE(pool.started());
}

TEST_F(EvEventLoopPoolTest, StartWithZeroThreadsReturnsBaseLoop) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(0);

    cppev::EvEventLoop* next = nullptr;
    runSync([this, &pool, &next]() {
        pool.start();
        next = pool.getNextLoop();
    });
    EXPECT_EQ(next, baseLoop_);
}

TEST_F(EvEventLoopPoolTest, StartWithMultipleThreadsAllLoopsSize) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(3);
    runSync([&pool]() { pool.start(); });

    // Give worker threads a moment to start.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    std::vector<cppev::EvEventLoop*> loops;
    runSync([&pool, &loops]() {
        loops = pool.getAllLoops();
    });
    // getAllLoops() returns worker loops only when threadNum > 0.
    EXPECT_EQ(loops.size(), static_cast<size_t>(3));
}

TEST_F(EvEventLoopPoolTest, GetNextLoopRoundRobin) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(3);
    runSync([&pool]() { pool.start(); });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    std::vector<cppev::EvEventLoop*> picked;
    runSync([&pool, &picked]() {
        for (int i = 0; i < 6; ++i) {
            picked.push_back(pool.getNextLoop());
        }
    });

    // With 3 workers, pattern should repeat every 3 calls.
    ASSERT_GE(picked.size(), static_cast<size_t>(6));
    EXPECT_EQ(picked[0], picked[3]);
    EXPECT_EQ(picked[1], picked[4]);
    EXPECT_EQ(picked[2], picked[5]);
}

TEST_F(EvEventLoopPoolTest, GetLoopForHashConsistent) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(3);
    runSync([&pool]() { pool.start(); });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    cppev::EvEventLoop* first = nullptr;
    cppev::EvEventLoop* second = nullptr;
    runSync([&pool, &first, &second]() {
        first  = pool.getLoopForHash(42);
        second = pool.getLoopForHash(42);
    });
    EXPECT_EQ(first, second);
}

TEST_F(EvEventLoopPoolTest, GetLoopForHashDistributed) {
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(3);
    runSync([&pool]() { pool.start(); });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    std::set<cppev::EvEventLoop*> seen;
    runSync([&pool, &seen]() {
        // Try enough hash values to cover all 3 workers.
        for (size_t h = 0; h < 30; ++h) {
            seen.insert(pool.getLoopForHash(h));
        }
    });
    EXPECT_GE(seen.size(), static_cast<size_t>(3));
}

TEST_F(EvEventLoopPoolTest, InitCallbackCalledPerThread) {
    std::atomic<int> initCount(0);
    cppev::EvEventLoopPool pool(baseLoop_);
    pool.setThreadNum(3);
    runSync([&pool, &initCount]() {
        pool.start([&initCount](cppev::EvEventLoop*) { ++initCount; });
    });

    // Allow worker threads to initialise.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(initCount.load(), 3);
}

}  // namespace
