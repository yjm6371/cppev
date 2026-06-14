#include "ev_instance_lock.h"

#include "ev_config.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace cppev {
namespace framework {

EvInstanceLock::EvInstanceLock(const std::string& lockFile)
    : path_(lockFile)
    , fd_(-1)
    , locked_(false)
{}

EvInstanceLock::EvInstanceLock(const EvConfig& cfg)
    : path_(cfg.lockFile())
    , fd_(-1)
    , locked_(false)
{}

EvInstanceLock::~EvInstanceLock() {
    if (!locked_) {
        return;
    }
    // close() releases the flock automatically (last fd on this open file desc).
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (!path_.empty()) {
        if (::unlink(path_.c_str()) < 0 && errno != ENOENT) {
            ::fprintf(stderr, "EvInstanceLock: cannot remove lock file '%s': %s\n",
                      path_.c_str(), ::strerror(errno));
        }
    }
}

bool EvInstanceLock::tryLock() {
    fd_ = ::open(path_.c_str(), O_WRONLY | O_CREAT, 0644);
    if (fd_ < 0) {
        ::fprintf(stderr, "EvInstanceLock: cannot open lock file '%s': %s\n",
                  path_.c_str(), ::strerror(errno));
        return false;
    }

    if (::flock(fd_, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK) {
            ::fprintf(stderr, "EvInstanceLock: another instance holds '%s'\n",
                      path_.c_str());
        } else {
            ::fprintf(stderr, "EvInstanceLock: flock '%s': %s\n",
                      path_.c_str(), ::strerror(errno));
        }
        ::close(fd_);
        fd_ = -1;
        return false;
    }

    // Truncate then write current PID so the file always reflects the live owner.
    if (::ftruncate(fd_, 0) < 0) {
        ::fprintf(stderr, "EvInstanceLock: ftruncate '%s': %s\n",
                  path_.c_str(), ::strerror(errno));
    }

    char buf[32];
    int len = ::snprintf(buf, sizeof(buf), "%d\n", static_cast<int>(::getpid()));
    if (len > 0) {
        ssize_t n = ::write(fd_, buf, static_cast<size_t>(len));
        if (n != len) {
            ::fprintf(stderr, "EvInstanceLock: failed to write pid to '%s'\n",
                      path_.c_str());
        }
    }

    locked_ = true;
    return true;
}

bool EvInstanceLock::isLocked() const {
    return locked_;
}

}  // namespace framework
}  // namespace cppev
