#include <ev_config.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

namespace {

// Removes leading and trailing ASCII whitespace from s in place.
void trimInPlace(std::string& s) {
    const char* ws = " \t\r\n";
    std::string::size_type first = s.find_first_not_of(ws);
    if (first == std::string::npos) {
        s.clear();
        return;
    }
    std::string::size_type last = s.find_last_not_of(ws);
    s = s.substr(first, last - first + 1);
}

}  // namespace

// ---------------------------------------------------------------------------
// parse
// ---------------------------------------------------------------------------

void EvConfig::parse(int argc, char* argv[]) {
    programName_ = (argc > 0 && argv[0]) ? argv[0] : "";

    // Derive a default app name from argv[0] (basename only).
    if (!programName_.empty() && appName_.empty()) {
        std::string::size_type slash = programName_.rfind('/');
        appName_ = (slash == std::string::npos)
                   ? programName_
                   : programName_.substr(slash + 1);
    }

    // First pass: handle --help and --config=PATH before anything else.
    // --config is loaded here so that subsequent CLI args can override it.
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (::strcmp(arg, "--help") == 0) {
            printUsage();
            ::exit(0);
        }
        if (::strncmp(arg, "--config=", 9) == 0) {
            const char* path = arg + 9;
            if (!loadFile(path)) {
                ::fprintf(stderr,
                          "EvConfig: cannot open config file '%s'\n", path);
            }
        }
    }

    // Second pass: parse all --key=value and --flag tokens.
    // These override any values loaded from the config file.
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];

        if (arg[0] != '-' || arg[1] != '-') {
            ::fprintf(stderr,
                      "EvConfig: unrecognised argument '%s' (expected --key[=value])\n",
                      arg);
            continue;
        }

        // Strip the leading "--".
        const char* body = arg + 2;
        const char* eq   = ::strchr(body, '=');

        std::string key;
        std::string value;

        if (eq != nullptr) {
            key   = std::string(body, static_cast<std::size_t>(eq - body));
            value = std::string(eq + 1);
        } else {
            // --flag with no '=' is treated as --flag=true.
            key   = std::string(body);
            value = "true";
        }

        if (key.empty()) {
            ::fprintf(stderr, "EvConfig: empty key in argument '%s'\n", arg);
            continue;
        }

        // --help and --config are already handled in the first pass; skip them
        // here so they do not reach parseOption() / the generic store.
        if (key == "help" || key == "config") {
            continue;
        }

        parseOption(key, value);
    }
}

// ---------------------------------------------------------------------------
// loadFile
// ---------------------------------------------------------------------------

bool EvConfig::loadFile(const std::string& path) {
    FILE* fp = ::fopen(path.c_str(), "r");
    if (!fp) {
        return false;
    }

    char line[512];
    int lineNo = 0;
    while (::fgets(line, static_cast<int>(sizeof(line)), fp)) {
        ++lineNo;

        // Strip trailing newline / CR.
        std::string s(line);
        std::string::size_type end = s.find_last_not_of("\r\n");
        if (end == std::string::npos) {
            continue;  // blank line
        }
        s = s.substr(0, end + 1);

        // Trim leading whitespace so indented comments/keys also work.
        std::string::size_type first = s.find_first_not_of(" \t");
        if (first == std::string::npos) {
            continue;  // whitespace-only line
        }
        s = s.substr(first);

        // Skip comment lines.
        if (s[0] == '#' || s[0] == ';') {
            continue;
        }

        // Split on the first '='.
        std::string::size_type eq = s.find('=');
        if (eq == std::string::npos) {
            ::fprintf(stderr,
                      "EvConfig: %s:%d: no '=' found, line skipped\n",
                      path.c_str(), lineNo);
            continue;
        }

        std::string key   = s.substr(0, eq);
        std::string value = s.substr(eq + 1);
        trimInPlace(key);
        trimInPlace(value);

        if (key.empty()) {
            ::fprintf(stderr,
                      "EvConfig: %s:%d: empty key, line skipped\n",
                      path.c_str(), lineNo);
            continue;
        }

        parseOption(key, value);
    }

    ::fclose(fp);
    return true;
}

// ---------------------------------------------------------------------------
// printUsage
// ---------------------------------------------------------------------------

void EvConfig::printUsage() const {
    const char* prog = programName_.empty() ? "<program>" : programName_.c_str();
    ::printf("Usage: %s [options]\n", prog);
    ::puts("  --config=PATH          load key=value config file (CLI args override)");
    ::puts("  --app-name=NAME        application name (default: argv[0])");
    ::puts("  --log-level=LEVEL      log verbosity: debug|info|warn (default: info)");
    ::puts("  --log-sink=SINK        log backend: stdout|stderr|syslog|udp|file (default: stdout)");
    ::puts("  --log-udp-host=HOST    UDP log host (default: 127.0.0.1)");
    ::puts("  --log-udp-port=PORT    UDP log port (default: 5140)");
    ::puts("  --log-file=PATH        log file path (required for --log-sink=file)");
    ::puts("  --log-max-size=BYTES   rotate log file at this size (default: 10485760)");
    ::puts("  --log-max-files=N      backup files to keep on rotation (default: 5)");
    ::puts("  --log-ring-entries=N   enable ring buffer with N entries; 0=off (default: 0)");
    ::puts("  --syslog-ident=IDENT   syslog identity (default: app name)");
    ::puts("  --reuse-port           enable SO_REUSEPORT on listen sockets");
    ::puts("  --daemon               run as a background daemon");
    ::puts("  --pid-file=PATH        write pid file after daemonizing");
    ::puts("  --daemon-chdir=PATH    chdir after daemonizing (optional)");
    ::puts("  --daemon-umask=OCT     umask after daemonizing, octal e.g. 027");
    ::puts("  --lock-file=PATH       single-instance flock guard file (optional)");
    ::puts("  --help                 show this help and exit");
}

// ---------------------------------------------------------------------------
// parseOption
// ---------------------------------------------------------------------------

bool EvConfig::parseOption(const std::string& key, const std::string& value) {
    if (key == "log-level") {
        if (value != "debug" && value != "info" && value != "warn") {
            ::fprintf(stderr,
                      "EvConfig: unknown log level '%s'; valid: debug|info|warn\n",
                      value.c_str());
        } else {
            logLevel_ = value;
        }
        return true;
    }
    if (key == "log-sink") {
        if (value != "stdout" && value != "stderr" && value != "syslog" &&
            value != "udp"    && value != "file") {
            ::fprintf(stderr,
                      "EvConfig: unknown log sink '%s'; "
                      "valid: stdout|stderr|syslog|udp|file\n",
                      value.c_str());
        } else {
            logSink_ = value;
            logSinkExplicit_ = true;
        }
        return true;
    }
    if (key == "log-file") {
        logFile_ = value;
        return true;
    }
    if (key == "log-max-size") {
        try {
            long long v = std::stoll(value);
            if (v < 0) { throw std::out_of_range("negative"); }
            logMaxSize_ = static_cast<std::size_t>(v);
        } catch (const std::exception&) {
            ::fprintf(stderr,
                      "EvConfig: invalid log-max-size '%s'\n", value.c_str());
        }
        return true;
    }
    if (key == "log-max-files") {
        try {
            int v = std::stoi(value);
            if (v < 0) { throw std::out_of_range("negative"); }
            logMaxFiles_ = v;
        } catch (const std::exception&) {
            ::fprintf(stderr,
                      "EvConfig: invalid log-max-files '%s'\n", value.c_str());
        }
        return true;
    }
    if (key == "log-ring-entries") {
        try {
            long long v = std::stoll(value);
            if (v < 0) { throw std::out_of_range("negative"); }
            logRingEntries_ = static_cast<std::size_t>(v);
        } catch (const std::exception&) {
            ::fprintf(stderr,
                      "EvConfig: invalid log-ring-entries '%s'\n", value.c_str());
        }
        return true;
    }
    if (key == "log-udp-host") {
        logUdpHost_ = value;
        return true;
    }
    if (key == "log-udp-port") {
        try {
            int port = std::stoi(value);
            if (port < 1 || port > 65535) {
                throw std::out_of_range("port out of range");
            }
            logUdpPort_ = static_cast<uint16_t>(port);
        } catch (const std::exception&) {
            ::fprintf(stderr,
                      "EvConfig: invalid log-udp-port '%s'; using default %u\n",
                      value.c_str(), static_cast<unsigned>(logUdpPort_));
        }
        return true;
    }
    if (key == "syslog-ident") {
        syslogIdent_ = value;
        return true;
    }
    if (key == "app-name") {
        appName_ = value;
        return true;
    }
    if (key == "reuse-port") {
        reusePort_ = (value == "true" || value == "1" || value == "yes");
        return true;
    }
    if (key == "daemon") {
        daemon_ = (value == "true" || value == "1" || value == "yes");
        return true;
    }
    if (key == "pid-file") {
        pidFile_ = value;
        return true;
    }
    if (key == "daemon-chdir") {
        daemonChdir_ = value;
        return true;
    }
    if (key == "daemon-umask") {
        char* end = nullptr;
        errno = 0;
        unsigned long u = ::strtoul(value.c_str(), &end, 8);
        if (errno != 0 || end == value.c_str() || *end != '\0' || u > 0777UL) {
            ::fprintf(stderr,
                      "EvConfig: invalid daemon-umask '%s'; expected octal e.g. 027\n",
                      value.c_str());
        } else {
            daemonUmaskSet_ = true;
            daemonUmask_    = static_cast<mode_t>(u);
        }
        return true;
    }
    if (key == "lock-file") {
        lockFile_ = value;
        return true;
    }
    // Store in generic map for get() / getInt() / has().
    options_[key] = value;
    return true;
}

// ---------------------------------------------------------------------------
// Framework-reserved accessors
// ---------------------------------------------------------------------------

std::string  EvConfig::logLevel()       const { return logLevel_;       }
std::string  EvConfig::logSink()        const {
    return logSinkExplicit_ ? logSink_ : defaultLogSink_;
}

void EvConfig::setDefaultLogSink(const std::string& sink) {
    defaultLogSink_ = sink;
}
std::string  EvConfig::logUdpHost()     const { return logUdpHost_;     }
uint16_t     EvConfig::logUdpPort()     const { return logUdpPort_;     }
std::string  EvConfig::logFile()        const { return logFile_;        }
std::size_t  EvConfig::logMaxSize()     const { return logMaxSize_;     }
int          EvConfig::logMaxFiles()    const { return logMaxFiles_;    }
std::size_t  EvConfig::logRingEntries() const { return logRingEntries_; }
std::string  EvConfig::syslogIdent() const {
    // Fall back to app name when no explicit ident was given.
    return syslogIdent_.empty() ? appName_ : syslogIdent_;
}
std::string EvConfig::appName()     const { return appName_;     }
bool        EvConfig::reusePort()   const { return reusePort_;   }
bool        EvConfig::daemon()      const { return daemon_;      }
std::string EvConfig::pidFile()     const { return pidFile_;     }
std::string EvConfig::daemonChdir() const { return daemonChdir_; }
bool        EvConfig::daemonUmaskSet() const { return daemonUmaskSet_; }
mode_t      EvConfig::daemonUmask() const { return daemonUmask_; }
std::string EvConfig::lockFile()    const { return lockFile_;    }

// ---------------------------------------------------------------------------
// Generic key-value store
// ---------------------------------------------------------------------------

std::string EvConfig::get(const std::string& key,
                          const std::string& defaultVal) const {
    std::map<std::string, std::string>::const_iterator it = options_.find(key);
    if (it == options_.end()) {
        return defaultVal;
    }
    return it->second;
}

int EvConfig::getInt(const std::string& key, int defaultVal) const {
    std::map<std::string, std::string>::const_iterator it = options_.find(key);
    if (it == options_.end()) {
        return defaultVal;
    }
    try {
        return std::stoi(it->second);
    } catch (const std::exception&) {
        ::fprintf(stderr,
                  "EvConfig: cannot convert '%s' to int for key '%s'\n",
                  it->second.c_str(), key.c_str());
        return defaultVal;
    }
}

bool EvConfig::has(const std::string& key) const {
    return options_.find(key) != options_.end();
}

}  // namespace framework
}  // namespace cppev
