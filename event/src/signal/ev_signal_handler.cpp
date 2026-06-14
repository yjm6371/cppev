#include "../../include/ev_signal_handler.h"
#include "../../include/ev_channel.h"
#include "../../include/ev_event_loop.h"

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

namespace cppev {

// ---------------------------------------------------------------------------
// Internal signal dispatch state (process-global)
// ---------------------------------------------------------------------------

namespace {

// One registered callback entry.
struct SignalEntry {
    EvEventLoop*          loop;
    std::function<void()> cb;
};

// Global pipe used by the async-signal-safe handler to communicate with the
// event loop.  Write end is written from the signal handler; read end is
// monitored by a Channel inside the loop that called installPipe() first.
int  g_pipeFd[2] = {-1, -1};

// Guards g_entries only; g_pipeFd is set up once and never changed after that.
std::mutex g_mutex;

// signum -> list of (loop, callback) pairs
std::map<int, std::vector<SignalEntry>> g_entries;

// Channel that reads from g_pipeFd[0].  Owned here so it lives as long as the
// process.  We create it lazily the first time add() is called.
std::unique_ptr<EvChannel> g_channel;

// Async-signal-safe signal handler: writes signum into the pipe.
void signalHandler(int signum) {
    char c = static_cast<char>(signum);
    // Ignore EINTR and partial writes; a dropped signal is acceptable here
    // because the caller can re-register if needed.
    ssize_t n;
    do {
        n = ::write(g_pipeFd[1], &c, 1);
    } while (n < 0 && errno == EINTR);
}

// Reads one byte from the pipe and dispatches to all registered callbacks
// for that signal number.  Runs in the loop thread.
void onReadable(EvTimestamp /*ts*/) {
    char c = 0;
    ssize_t n;
    while (true) {
        n = ::read(g_pipeFd[0], &c, 1);
        if (n == 1) {
            int signum = static_cast<int>(static_cast<unsigned char>(c));
            std::vector<SignalEntry> entries;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                std::map<int, std::vector<SignalEntry>>::iterator it =
                    g_entries.find(signum);
                if (it != g_entries.end()) {
                    entries = it->second;
                }
            }
            for (size_t i = 0; i < entries.size(); ++i) {
                entries[i].loop->runInLoop(entries[i].cb);
            }
        } else {
            // EAGAIN means no more bytes available; anything else is an error.
            break;
        }
    }
}

// Creates the pipe and the Channel the first time it is needed.
// Must be called while holding g_mutex (or before any other thread touches it).
void ensurePipe(EvEventLoop* loop) {
    if (g_pipeFd[0] >= 0) {
        return;
    }
    if (::pipe(g_pipeFd) < 0) {
        ::perror("pipe");
        ::abort();
    }
    // Make both ends non-blocking and close-on-exec.
    for (int i = 0; i < 2; ++i) {
        int flags = ::fcntl(g_pipeFd[i], F_GETFL, 0);
        ::fcntl(g_pipeFd[i], F_SETFL, flags | O_NONBLOCK);
        ::fcntl(g_pipeFd[i], F_SETFD, FD_CLOEXEC);
    }
    g_channel.reset(new EvChannel(loop, g_pipeFd[0]));
    g_channel->setReadCallback(onReadable);
    // Post enableReading() to the loop thread so that add() can be called
    // from any thread, not just the loop thread.
    EvChannel* ch = g_channel.get();
    loop->runInLoop([ch](){ ch->enableReading(); });
}

}  // anonymous namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void EvSignalHandler::add(EvEventLoop* loop, int signum,
                           std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(g_mutex);
    ensurePipe(loop);

    SignalEntry entry;
    entry.loop = loop;
    entry.cb   = std::move(cb);
    g_entries[signum].push_back(entry);

    // Install the low-level signal handler if this is the first registration
    // for this signal number.
    if (g_entries[signum].size() == 1) {
        struct sigaction sa;
        ::memset(&sa, 0, sizeof sa);
        sa.sa_handler = signalHandler;
        ::sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        if (::sigaction(signum, &sa, nullptr) < 0) {
            ::perror("sigaction");
        }
    }
}

void EvSignalHandler::remove(EvEventLoop* loop, int signum) {
    std::lock_guard<std::mutex> lock(g_mutex);

    std::map<int, std::vector<SignalEntry>>::iterator it =
        g_entries.find(signum);
    if (it == g_entries.end()) {
        return;
    }

    std::vector<SignalEntry>& vec = it->second;
    for (std::vector<SignalEntry>::iterator vit = vec.begin();
         vit != vec.end(); ) {
        if (vit->loop == loop) {
            vit = vec.erase(vit);
        } else {
            ++vit;
        }
    }

    // When no callbacks remain, set the disposition to SIG_IGN (ignore) to
    // prevent accidental process termination for signals whose default action
    // is "terminate". Call reset() explicitly if the default disposition is
    // desired.
    if (vec.empty()) {
        g_entries.erase(it);
        ::signal(signum, SIG_IGN);
    }
}

void EvSignalHandler::ignore(int signum) {
    ::signal(signum, SIG_IGN);
}

void EvSignalHandler::reset(int signum) {
    ::signal(signum, SIG_DFL);
}

void EvSignalHandler::detachLoop(EvEventLoop* loop) {
    std::lock_guard<std::mutex> lock(g_mutex);

    // Remove all entries belonging to this loop so no dangling pointer remains.
    for (std::map<int, std::vector<SignalEntry>>::iterator mit = g_entries.begin();
         mit != g_entries.end(); ) {
        std::vector<SignalEntry>& vec = mit->second;
        for (std::vector<SignalEntry>::iterator vit = vec.begin();
             vit != vec.end(); ) {
            if (vit->loop == loop) {
                vit = vec.erase(vit);
            } else {
                ++vit;
            }
        }
        if (vec.empty()) {
            mit = g_entries.erase(mit);
        } else {
            ++mit;
        }
    }

    // If the global channel is owned by this loop, detach it from the poller
    // before the loop and its poller are destroyed.  The channel object itself
    // lives until process exit (it is a global); we just clear its event
    // interest so ~EvChannel's assertion passes.
    if (g_channel && g_channel->ownerLoop() == loop) {
        g_channel->disableAll();
        g_channel->remove();
    }
}

}  // namespace cppev
