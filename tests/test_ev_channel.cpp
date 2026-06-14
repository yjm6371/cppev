#include <ev_channel.h>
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
#include <unistd.h>

namespace {

// ---------------------------------------------------------------------------
// Fixture: background event loop + a pipe for real fd tests.
// ---------------------------------------------------------------------------

class EvChannelTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(::pipe(pipeFds_), 0);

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
        ::close(pipeFds_[0]);
        ::close(pipeFds_[1]);
    }

    // Runs cb synchronously on the loop thread.
    void runSync(std::function<void()> cb,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
        std::promise<void> done;
        std::future<void> f = done.get_future();
        loop_->runInLoop([&cb, &done]() {
            cb();
            done.set_value();
        });
        ASSERT_EQ(f.wait_for(timeout), std::future_status::ready);
    }

    int pipeFds_[2] = {-1, -1};   // [0] = read end, [1] = write end
    cppev::EvEventLoop* loop_ {nullptr};
    std::thread loopThread_;
};

// ---------------------------------------------------------------------------
// State accessor tests (can run on any thread; channel is only created/queried
// from the loop thread to satisfy the loop-thread-only assertions inside impl)
// ---------------------------------------------------------------------------

TEST_F(EvChannelTest, InitialStateIsNoneEvent) {
    bool result = false;
    runSync([this, &result]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        result = ch.isNoneEvent();
    });
    EXPECT_TRUE(result);
}

TEST_F(EvChannelTest, EnableReadingSetsFlag) {
    bool reading = false;
    runSync([this, &reading]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        ch.enableReading();
        reading = ch.isReading();
        ch.disableAll();
        ch.remove();
    });
    EXPECT_TRUE(reading);
}

TEST_F(EvChannelTest, DisableReadingClearsFlag) {
    bool reading = true;
    runSync([this, &reading]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        ch.enableReading();
        ch.disableReading();
        reading = ch.isReading();
        ch.disableAll();
        ch.remove();
    });
    EXPECT_FALSE(reading);
}

TEST_F(EvChannelTest, EnableWritingSetsFlag) {
    bool writing = false;
    runSync([this, &writing]() {
        cppev::EvChannel ch(loop_, pipeFds_[1]);
        ch.enableWriting();
        writing = ch.isWriting();
        ch.disableAll();
        ch.remove();
    });
    EXPECT_TRUE(writing);
}

TEST_F(EvChannelTest, DisableWritingClearsFlag) {
    bool writing = true;
    runSync([this, &writing]() {
        cppev::EvChannel ch(loop_, pipeFds_[1]);
        ch.enableWriting();
        ch.disableWriting();
        writing = ch.isWriting();
        ch.disableAll();
        ch.remove();
    });
    EXPECT_FALSE(writing);
}

TEST_F(EvChannelTest, DisableAllClearsAll) {
    bool none = false;
    runSync([this, &none]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        ch.enableReading();
        ch.enableWriting();
        ch.disableAll();
        none = ch.isNoneEvent();
        ch.remove();
    });
    EXPECT_TRUE(none);
}

TEST_F(EvChannelTest, FdAccessor) {
    int fd = -1;
    runSync([this, &fd]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        fd = ch.fd();
    });
    EXPECT_EQ(fd, pipeFds_[0]);
}

TEST_F(EvChannelTest, OwnerLoopAccessor) {
    cppev::EvEventLoop* owner = nullptr;
    runSync([this, &owner]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        owner = ch.ownerLoop();
    });
    EXPECT_EQ(owner, loop_);
}

// ---------------------------------------------------------------------------
// Read callback fired when data arrives on the pipe
// ---------------------------------------------------------------------------

TEST_F(EvChannelTest, ReadCallbackFiredOnPipeWrite) {
    std::atomic<bool> cbFired(false);
    std::promise<void> fired;
    std::future<void> firedFuture = fired.get_future();
    std::atomic<bool> promiseSet(false);

    std::unique_ptr<cppev::EvChannel> channel;

    runSync([this, &channel, &cbFired, &fired, &promiseSet]() {
        channel.reset(new cppev::EvChannel(loop_, pipeFds_[0]));
        channel->setReadCallback([this, &cbFired, &fired, &promiseSet](cppev::EvTimestamp) {
            // Drain the pipe so epoll doesn't re-trigger.
            char buf[64];
            { ssize_t _r = ::read(pipeFds_[0], buf, sizeof(buf)); (void)_r; }
            cbFired.store(true);
            // set_value only once.
            bool expected = false;
            if (promiseSet.compare_exchange_strong(expected, true)) {
                fired.set_value();
            }
        });
        channel->enableReading();
    });

    // Write data from this (non-loop) thread to trigger the read event.
    const char msg[] = "x";
    ASSERT_EQ(::write(pipeFds_[1], msg, 1), static_cast<ssize_t>(1));

    ASSERT_EQ(firedFuture.wait_for(std::chrono::seconds(2)),
              std::future_status::ready);
    EXPECT_TRUE(cbFired.load());

    // Clean up channel on the loop thread.
    runSync([&channel]() {
        channel->disableAll();
        channel->remove();
        channel.reset();
    });
}

// ---------------------------------------------------------------------------
// tie() guard: callback must not fire after the tied object is destroyed
// ---------------------------------------------------------------------------

TEST_F(EvChannelTest, TieGuardsAgainstDestroyedOwner) {
    std::atomic<int> cbCount(0);
    std::unique_ptr<cppev::EvChannel> channel;

    // Create a shared_ptr "owner" and tie the channel to it.
    std::shared_ptr<int> owner = std::make_shared<int>(1);

    runSync([this, &channel, &owner, &cbCount]() {
        channel.reset(new cppev::EvChannel(loop_, pipeFds_[0]));
        channel->tie(owner);
        channel->setReadCallback([this, &cbCount](cppev::EvTimestamp) {
            // Drain the pipe so epoll doesn't spin.
            char buf[64];
            { ssize_t _r = ::read(pipeFds_[0], buf, sizeof(buf)); (void)_r; }
            ++cbCount;
        });
        channel->enableReading();
    });

    // Destroy the owner before triggering an event.
    owner.reset();

    // Write data — the callback should NOT fire because the tied object is gone.
    const char msg[] = "y";
    ASSERT_EQ(::write(pipeFds_[1], msg, 1), static_cast<ssize_t>(1));

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(cbCount.load(), 0);

    runSync([&channel]() {
        channel->disableAll();
        channel->remove();
        channel.reset();
    });
}

// ---------------------------------------------------------------------------
// remove() after disableAll() must not crash or leak
// ---------------------------------------------------------------------------

TEST_F(EvChannelTest, RemoveAfterDisableAllIsClean) {
    bool ok = false;
    runSync([this, &ok]() {
        cppev::EvChannel ch(loop_, pipeFds_[0]);
        ch.enableReading();
        ch.disableAll();
        ch.remove();
        ok = true;
    });
    EXPECT_TRUE(ok);
}

}  // namespace
