#include "ev_daemon.h"

#include "ev_config.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cppev {
namespace framework {

namespace {

void fail(const char* msg) {
    ::fprintf(stderr, "EvDaemon: %s: %s\n", msg, ::strerror(errno));
    ::_exit(1);
}

bool writePidFile(const std::string& path) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        ::fprintf(stderr, "EvDaemon: cannot create pid file '%s': %s\n",
                  path.c_str(), ::strerror(errno));
        return false;
    }

    char buf[32];
    int len = ::snprintf(buf, sizeof(buf), "%d\n", static_cast<int>(::getpid()));
    if (len <= 0) {
        ::close(fd);
        return false;
    }

    ssize_t n = ::write(fd, buf, static_cast<size_t>(len));
    ::close(fd);
    if (n != len) {
        ::fprintf(stderr, "EvDaemon: failed to write pid file '%s'\n", path.c_str());
        return false;
    }
    return true;
}

EvDaemonOptions optionsFromConfig(const EvConfig& cfg) {
    EvDaemonOptions opts;
    opts.pidFile       = cfg.pidFile();
    opts.workingDir    = cfg.daemonChdir();
    opts.umaskVal      = cfg.daemonUmaskSet() ? static_cast<int>(cfg.daemonUmask()) : -1;
    opts.redirectStdio = true;
    return opts;
}

}  // anonymous namespace

EvDaemon::EvDaemon(const EvDaemonOptions& opts)
    : opts_(opts)
    , pidFileWritten_(false)
{}

EvDaemon::EvDaemon(const EvConfig& cfg)
    : opts_(optionsFromConfig(cfg))
    , pidFileWritten_(false)
{}

EvDaemon::~EvDaemon() {
    if (!pidFileWritten_ || opts_.pidFile.empty()) {
        return;
    }
    if (::unlink(opts_.pidFile.c_str()) < 0 && errno != ENOENT) {
        ::fprintf(stderr, "EvDaemon: cannot remove pid file '%s': %s\n",
                  opts_.pidFile.c_str(), ::strerror(errno));
    }
}

bool EvDaemon::start() {
    pid_t pid = ::fork();
    if (pid < 0) {
        fail("first fork");
    }
    if (pid > 0) {
        ::_exit(0);
    }

    if (::setsid() < 0) {
        fail("setsid");
    }

    pid = ::fork();
    if (pid < 0) {
        fail("second fork");
    }
    if (pid > 0) {
        ::_exit(0);
    }

    if (!opts_.workingDir.empty()) {
        if (::chdir(opts_.workingDir.c_str()) < 0) {
            fail("chdir");
        }
    }

    if (opts_.umaskVal >= 0) {
        ::umask(static_cast<mode_t>(opts_.umaskVal));
    }

    if (opts_.redirectStdio) {
        int nullFd = ::open("/dev/null", O_RDWR);
        if (nullFd < 0) {
            fail("open /dev/null");
        }
        if (::dup2(nullFd, STDIN_FILENO) < 0 ||
            ::dup2(nullFd, STDOUT_FILENO) < 0 ||
            ::dup2(nullFd, STDERR_FILENO) < 0) {
            ::close(nullFd);
            fail("dup2 stdio");
        }
        if (nullFd > STDERR_FILENO) {
            ::close(nullFd);
        }
    }

    if (!opts_.pidFile.empty()) {
        if (!writePidFile(opts_.pidFile)) {
            ::_exit(1);
        }
        pidFileWritten_ = true;
    }

    return true;
}

}  // namespace framework
}  // namespace cppev
