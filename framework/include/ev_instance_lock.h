// ev_instance_lock.h — single-instance guard via flock
//
// Prevents more than one instance of a process from running at the same time.
// Uses flock(LOCK_EX|LOCK_NB) on a file so the OS releases the lock
// automatically when the process dies (including crashes), with no TOCTOU race.
//
// Typical usage (non-daemon):
//
//   cppev::framework::EvInstanceLock lock(cfg.lockFile());
//   if (!lock.tryLock()) {
//       ::fprintf(stderr, "another instance is already running\n");
//       return 1;
//   }
//   MyApp app(cfg);
//   app.run();
//   // ~EvInstanceLock() releases the lock and removes the file
//
// Daemon usage — the lock survives double-fork because fork() duplicates the
// fd and flock is released only when all fds to the same open file description
// are closed.  Acquire the lock before calling EvDaemon::start():
//
//   cppev::framework::EvInstanceLock lock(cfg.lockFile());
//   if (!lock.tryLock()) {
//       ::fprintf(stderr, "another instance is already running\n");
//       return 1;
//   }
//   cppev::framework::EvDaemon daemon(cfg);
//   if (!daemon.start()) { return 0; }   // daemon child continues
//   MyApp app(cfg);
//   app.run();
//   // ~EvInstanceLock() then ~EvDaemon() clean up
#pragma once

#include <string>

namespace cppev {
namespace framework {

class EvConfig;

// RAII single-instance guard.  Call tryLock() once after construction.
// The destructor releases the flock and removes the lock file.
class EvInstanceLock {
public:
    explicit EvInstanceLock(const std::string& lockFile);

    // Builds the lock file path from cfg.lockFile().
    explicit EvInstanceLock(const EvConfig& cfg);

    // Releases the flock (closes fd) and removes the lock file if locked.
    ~EvInstanceLock();

    // Attempts a non-blocking exclusive flock.
    // Returns true if the lock was acquired (this process is the sole instance).
    // Returns false if another instance already holds the lock.
    // Writes the current PID to the lock file on success.
    // Must be called exactly once.
    bool tryLock();

    // Returns true if this object currently holds the lock.
    bool isLocked() const;

    EvInstanceLock(const EvInstanceLock&) = delete;
    EvInstanceLock& operator=(const EvInstanceLock&) = delete;

private:
    std::string path_;
    int         fd_;
    bool        locked_;
};

}  // namespace framework
}  // namespace cppev
