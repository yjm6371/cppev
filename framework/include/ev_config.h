// ev_config.h — command-line argument parser and application configuration base
//
// EvConfig parses argc/argv and stores the resulting key-value pairs.  It is
// designed to be subclassed: user code derives from EvConfig, overrides
// parseOption() to handle application-specific flags, and optionally overrides
// printUsage() to add custom help text.
//
// Supported argv formats:
//   --key=value      key/value pair
//   --flag           boolean flag (equivalent to --flag=true)
//   --help           print usage and exit(0)
//
// Configuration file:
//   --config=PATH    load a flat key=value file before parsing other CLI args.
//                    The file format mirrors --key=value: each non-empty,
//                    non-comment line must be "key=value".  Lines beginning
//                    with '#' or ';' are treated as comments.  Optional
//                    whitespace around '=' is trimmed.  CLI arguments always
//                    override file values (file is loaded first).
//                    loadFile() may also be called explicitly before parse().
//
// Framework-reserved keys (handled by the base class):
//   --config=PATH          load key=value config file first
//   --log-level=LEVEL      "debug" | "info" | "warn"  (default: "info")
//   --log-sink=SINK        "stdout" | "stderr" | "syslog" | "udp" | "file" (default: "stdout")
//   --log-udp-host=HOST    UDP log destination host    (default: "127.0.0.1")
//   --log-udp-port=PORT    UDP log destination port    (default: 5140)
//   --log-file=PATH        log file path (required when --log-sink=file)
//   --log-max-size=BYTES   rotate log file at this size in bytes (default: 10485760)
//   --log-max-files=N      number of backup files to keep (default: 5)
//   --log-ring-entries=N   enable in-memory ring buffer with N entries; 0 = off
//   --syslog-ident=IDENT   syslog identity string      (default: app name)
//   --app-name=NAME        application name            (default: argv[0])
//   --reuse-port           enable SO_REUSEPORT         (default: false)
//   --daemon               run as a background daemon  (default: false)
//   --pid-file=PATH        write pid file after daemonizing (optional)
//   --daemon-chdir=PATH    chdir to PATH after daemonizing (optional)
//   --daemon-umask=OCT     umask after daemonizing, octal e.g. 027 (optional)
//   --lock-file=PATH       single-instance flock guard file (optional)
//
// Extending example:
//
//   class MyConfig : public cppev::framework::EvConfig {
//   public:
//       uint16_t port() const { return port_; }
//
//   protected:
//       void printUsage() const override {
//           EvConfig::printUsage();
//           std::puts("  --port=N      listen port (default: 9000)");
//       }
//
//       bool parseOption(const std::string& key,
//                        const std::string& value) override {
//           if (key == "port") {
//               port_ = static_cast<uint16_t>(std::stoi(value));
//               return true;
//           }
//           return EvConfig::parseOption(key, value);
//       }
//
//   private:
//       uint16_t port_ {9000};
//   };
//
//   // main():
//   MyConfig cfg;
//   cfg.parse(argc, argv);   // --config=PATH is handled automatically
//
//   // or: explicit file first, CLI overrides
//   cfg.loadFile("/etc/myapp.conf");
//   cfg.parse(argc, argv);
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <sys/types.h>

namespace cppev {
namespace framework {

class EvConfig {
public:
    // Parses argv[1..argc-1].
    // If --help is present (anywhere in argv), calls printUsage() then
    // exit(0) immediately — no further parsing is performed.
    // If --config=PATH is present, the file is loaded before processing
    // other arguments, so remaining CLI arguments override file values.
    // Unrecognised entries (not starting with "--", or malformed) emit a
    // warning to stderr and are skipped.
    // argv[0] (the program name) is stored and made available to printUsage().
    void parse(int argc, char* argv[]);

    // Loads key=value pairs from path.  Lines starting with '#' or ';' are
    // treated as comments; empty lines are ignored; optional whitespace around
    // '=' is trimmed.  Calls parseOption() for each entry so subclass
    // overrides are honoured.  Returns true on success, false if the file
    // cannot be opened.  Typically called before parse() so that CLI
    // arguments override file values.
    bool loadFile(const std::string& path);

    // -- Framework-reserved accessors -------------------------------------------

    // Verbosity level supplied via --log-level=LEVEL.  Default: "info".
    std::string logLevel()    const;

    // Log output backend.  Default "stdout" unless setDefaultLogSink() was used
    // and --log-sink was not given on the command line.
    std::string logSink()     const;

    // Default log sink for apps that reserve stdout for user I/O (e.g. chat).
    void setDefaultLogSink(const std::string& sink);

    // UDP log destination host (used when logSink() == "udp").
    std::string logUdpHost()  const;

    // UDP log destination port (used when logSink() == "udp").  Default: 5140.
    uint16_t    logUdpPort()  const;

    // Log file path (used when logSink() == "file").  Default: "".
    std::string logFile()     const;

    // Maximum log file size in bytes before rotation.  Default: 10 MiB.
    // Effective only when logSink() == "file".
    std::size_t logMaxSize()  const;

    // Number of backup log files to keep.  Default: 5.
    // Effective only when logSink() == "file".
    int         logMaxFiles() const;

    // In-memory ring buffer capacity (number of entries).  0 = disabled.
    // When > 0, EvApp calls EvLogger::instance().enableRingBuffer(N).
    std::size_t logRingEntries() const;

    // Syslog identity string (used when logSink() == "syslog").
    // Falls back to appName() when empty.
    std::string syslogIdent() const;

    // Application name, set via --app-name=NAME or derived from argv[0].
    std::string appName()     const;

    // True when --reuse-port was passed.  Default: false.
    bool        reusePort()   const;

    // True when --daemon was passed.  Default: false.
    bool        daemon()      const;

    // Pid file path from --pid-file=PATH.  Empty when not set.
    std::string pidFile()     const;

    // Working directory from --daemon-chdir=PATH.  Empty means no chdir.
    std::string daemonChdir()  const;

    // True when --daemon-umask=OCT was passed.
    bool        daemonUmaskSet() const;

    // Umask from --daemon-umask=OCT (octal).  Meaningful only when
    // daemonUmaskSet() is true.
    mode_t      daemonUmask() const;

    // Lock file path from --lock-file=PATH.  When non-empty, caller should
    // construct an EvInstanceLock with this path before starting the daemon.
    // Empty when not set.
    std::string lockFile()    const;

    virtual ~EvConfig() = default;

protected:
    // Prints a usage summary to stdout.  The base implementation covers the
    // framework-reserved options.  Subclasses should call
    // EvConfig::printUsage() first, then append their own lines:
    //
    //   void printUsage() const override {
    //       EvConfig::printUsage();
    //       std::puts("  --port=N      listen port (default: 9000)");
    //   }
    virtual void printUsage() const;

    // Called for each --key[=value] token found in argv or in a config file.
    // Return true if the option was recognised and consumed; return false to
    // let the base class handle it (stores in the generic map).
    // Framework keys (log-level, reuse-port, config) are handled by the base
    // implementation before this method returns, so subclasses only see
    // application-specific keys when they call EvConfig::parseOption().
    virtual bool parseOption(const std::string& key,
                             const std::string& value);

    // -- Generic key-value store (available to subclasses) ----------------------

    // Returns the value associated with key, or defaultVal if not present.
    std::string get(const std::string& key,
                    const std::string& defaultVal = "") const;

    // Converts the stored value to int; returns defaultVal on missing or error.
    int  getInt(const std::string& key, int defaultVal = 0) const;

    // Returns true if key was stored in the generic map.
    bool has(const std::string& key) const;

private:
    std::string  programName_;
    std::map<std::string, std::string> options_;
    std::string  logLevel_       {"info"};
    std::string  logSink_        {"stdout"};
    std::string  defaultLogSink_ {"stdout"};
    bool         logSinkExplicit_ {false};
    std::string  logUdpHost_     {"127.0.0.1"};
    uint16_t     logUdpPort_     {5140};
    std::string  logFile_;
    std::size_t  logMaxSize_     {10 * 1024 * 1024};  // 10 MiB
    int          logMaxFiles_    {5};
    std::size_t  logRingEntries_ {0};
    std::string  syslogIdent_;
    std::string  appName_;
    bool         reusePort_      {false};
    bool         daemon_         {false};
    std::string  pidFile_;
    std::string  daemonChdir_;
    bool         daemonUmaskSet_ {false};
    mode_t       daemonUmask_    {022};
    std::string  lockFile_;
};

}  // namespace framework
}  // namespace cppev
