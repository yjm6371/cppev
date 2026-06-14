// ev_daemon.h — RAII Unix daemon helper
//
// Construct an EvDaemon object from main() after EvConfig::parse() and before
// constructing EvApp.  Call start() to perform double-fork daemonization; the
// method returns true only in the final daemon child (parent and intermediate
// child both call _exit(0)).  The destructor automatically removes the pid file.
//
// Typical usage:
//
//   MyConfig cfg;
//   cfg.parse(argc, argv);
//   if (cfg.daemon()) {
//       cppev::framework::EvDaemon daemon(cfg);
//       if (!daemon.start()) {
//           return 0;   // parent process — should not be reached
//       }
//       MyApp app(cfg);
//       app.run();
//       // ~EvDaemon() runs here; pid file is removed automatically
//   } else {
//       MyApp app(cfg);
//       app.run();
//   }
//
// When running as a daemon, configure logging via syslog or file — stdout is
// redirected to /dev/null after start() returns.
#pragma once

#include <sys/types.h>

#include <string>

namespace cppev {
namespace framework {

class EvConfig;

struct EvDaemonOptions {
    std::string pidFile;
    std::string workingDir;
    // -1 means "do not change umask"; any non-negative value is applied via ::umask()
    int         umaskVal;
    bool        redirectStdio;

    EvDaemonOptions()
        : umaskVal(-1)
        , redirectStdio(true)
    {}
};

// RAII wrapper around Unix double-fork daemonization.
// The destructor removes the pid file written by start().
// Keep the object alive until main() returns (or until the daemon exits).
class EvDaemon {
public:
    explicit EvDaemon(const EvDaemonOptions& opts);

    // Builds options from the framework daemon-related EvConfig keys.
    explicit EvDaemon(const EvConfig& cfg);

    // Removes the pid file if one was written by start().
    ~EvDaemon();

    // Classic double-fork daemon.  Parent and intermediate child call _exit(0);
    // returns true only in the final daemon process.
    // Must be called exactly once.
    bool start();

    EvDaemon(const EvDaemon&) = delete;
    EvDaemon& operator=(const EvDaemon&) = delete;

private:
    EvDaemonOptions opts_;
    bool            pidFileWritten_;
};

}  // namespace framework
}  // namespace cppev
