#include <ev_signal_handler.h>
#include <ev_event_loop.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Suite-level fixture: one loop for the entire test binary.
// EvSignalHandler stores a process-global pipe+channel that points to the
// loop used on the first add() call.  To keep things sane, we start one loop
// per process (here, per GTest binary) and share it across all signal tests.
// ---------------------------------------------------------------------------

class EvSignalHandlerTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        std::mutex mu;
        std::condition_variable cv;
        bool loopReady = false;

        s_loopThread_ = std::thread([&mu, &cv, &loopReady]() {
            cppev::EvEventLoop loop;
            {
                std::lock_guard<std::mutex> lk(mu);
                s_loop_ = &loop;
                loopReady = true;
            }
            cv.notify_one();
            // loop() blocks; loop object is destroyed in this thread when done.
            loop.loop();
            s_loop_ = nullptr;
        });

        std::unique_lock<std::mutex> lk(mu);
        cv.wait_for(lk, std::chrono::seconds(5), [&loopReady]() { return loopReady; });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    static void TearDownTestSuite() {
        if (s_loop_) {
            s_loop_->quit();
        }
        if (s_loopThread_.joinable()) {
            s_loopThread_.join();
        }
    }

    // Executes cb synchronously on the shared loop thread.
    static void runSync(std::function<void()> cb,
                        std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
        std::promise<void> done;
        std::future<void> f = done.get_future();
        s_loop_->runInLoop([&cb, &done]() {
            cb();
            done.set_value();
        });
        (void)f.wait_for(timeout);
    }

    static cppev::EvEventLoop* s_loop_;
    static std::thread s_loopThread_;
};

cppev::EvEventLoop* EvSignalHandlerTest::s_loop_ = nullptr;
std::thread EvSignalHandlerTest::s_loopThread_;

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// ignore(SIGPIPE) + send SIGPIPE to self must not crash the process.
TEST_F(EvSignalHandlerTest, IgnoreSignalDoesNotCrash) {
    cppev::EvSignalHandler::ignore(SIGPIPE);
    ::kill(::getpid(), SIGPIPE);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    SUCCEED();
}

// reset(SIGPIPE) after ignore() must not crash.
TEST_F(EvSignalHandlerTest, ResetSignalDoesNotCrash) {
    cppev::EvSignalHandler::ignore(SIGPIPE);
    cppev::EvSignalHandler::reset(SIGPIPE);
    // Re-ignore so later SIGPIPE from broken sockets doesn't kill the process.
    cppev::EvSignalHandler::ignore(SIGPIPE);
    SUCCEED();
}

// add() + raise signal → callback fires on the loop thread.
// add() must be called from the loop thread on first use because ensurePipe()
// calls EvChannel::enableReading() which asserts loop thread.
TEST_F(EvSignalHandlerTest, AddAndReceiveSignal) {
    std::atomic<bool> fired(false);
    std::promise<void> done;
    std::future<void> doneFuture = done.get_future();

    runSync([&fired, &done]() {
        cppev::EvSignalHandler::add(s_loop_, SIGUSR1, [&fired, &done]() {
            fired.store(true);
            done.set_value();
        });
    });

    ::kill(::getpid(), SIGUSR1);

    ASSERT_EQ(doneFuture.wait_for(std::chrono::seconds(3)),
              std::future_status::ready);
    EXPECT_TRUE(fired.load());

    cppev::EvSignalHandler::remove(s_loop_, SIGUSR1);
}

// Two callbacks registered for the same signal both execute, in order.
TEST_F(EvSignalHandlerTest, MultipleCallbacksSameSignal) {
    std::vector<int> order;
    std::mutex orderMu;
    std::promise<void> done;
    std::future<void> doneFuture = done.get_future();
    std::atomic<int> count(0);

    runSync([&order, &orderMu, &count, &done]() {
        cppev::EvSignalHandler::add(s_loop_, SIGUSR2,
            [&order, &orderMu, &count]() {
                std::lock_guard<std::mutex> lk(orderMu);
                order.push_back(1);
                ++count;
            });
        cppev::EvSignalHandler::add(s_loop_, SIGUSR2,
            [&order, &orderMu, &count, &done]() {
                std::lock_guard<std::mutex> lk(orderMu);
                order.push_back(2);
                if (++count >= 2) {
                    done.set_value();
                }
            });
    });

    ::kill(::getpid(), SIGUSR2);

    ASSERT_EQ(doneFuture.wait_for(std::chrono::seconds(3)),
              std::future_status::ready);

    std::lock_guard<std::mutex> lk(orderMu);
    ASSERT_EQ(order.size(), static_cast<size_t>(2));
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);

    cppev::EvSignalHandler::remove(s_loop_, SIGUSR2);
}

// remove() then raise signal → callback no longer fires.
TEST_F(EvSignalHandlerTest, RemoveStopsCallbacks) {
    std::atomic<int> count(0);

    runSync([&count]() {
        cppev::EvSignalHandler::add(s_loop_, SIGUSR1,
            [&count]() { ++count; });
    });

    cppev::EvSignalHandler::remove(s_loop_, SIGUSR1);

    // After remove(), the default disposition (terminate) is restored.
    // Ignore the signal before raising it so the process doesn't die.
    cppev::EvSignalHandler::ignore(SIGUSR1);

    ::kill(::getpid(), SIGUSR1);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    EXPECT_EQ(count.load(), 0);

    // Restore default for SIGUSR1 so other tests are unaffected.
    cppev::EvSignalHandler::reset(SIGUSR1);
}

}  // namespace
