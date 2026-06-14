#include <ev_app.h>

#include <ev_logger.h>

#include <csignal>
#include <thread>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

namespace {

EvLogLevel parseLogLevel(const std::string& s) {
    if (s == "debug") { return EvLogLevel::kDebug; }
    if (s == "warn")  { return EvLogLevel::kWarn;  }
    if (s == "error") { return EvLogLevel::kError; }
    return EvLogLevel::kInfo;
}

}  // anonymous namespace

// ---------------------------------------------------------------------------
// construction / destruction
// ---------------------------------------------------------------------------

void EvApp::installDefaultSignals() {
    // SIGPIPE must never kill the process; suppress it at the OS level so it
    // is never delivered to the signal handler at all.
    EvSignalHandler::ignore(SIGPIPE);

    // Route the three most common termination/reload signals into handleSignal().
    watchSignal(SIGINT);
    watchSignal(SIGTERM);
    watchSignal(SIGHUP);
}

void EvApp::applyConfig(const EvConfig& cfg) {
    name_ = cfg.appName();

    if (cfg.daemon() && cfg.logSink() == "stdout") {
        ::fprintf(stderr,
                  "EvApp: --daemon with --log-sink=stdout is ineffective; "
                  "use syslog or file\n");
    }

    EvLogger::instance().setLevel(parseLogLevel(cfg.logLevel()));

    const std::string& sink = cfg.logSink();
    if (sink == "syslog") {
        // syslogIdent() already falls back to appName when ident is empty.
        syslogIdentBuf_ = cfg.syslogIdent();
        EvLogger::instance().useSyslog(syslogIdentBuf_.c_str());
    } else if (sink == "udp") {
        EvLogger::instance().useUdp(cfg.logUdpHost().c_str(), cfg.logUdpPort());
    } else if (sink == "file") {
        if (cfg.logFile().empty()) {
            ::fprintf(stderr,
                      "EvApp: --log-sink=file requires --log-file=PATH; "
                      "falling back to stdout\n");
            EvLogger::instance().useStdout();
        } else {
            EvLogger::instance().useFile(cfg.logFile(),
                                         cfg.logMaxSize(),
                                         cfg.logMaxFiles());
        }
    } else if (sink == "stderr") {
        EvLogger::instance().useStderr();
    } else {
        EvLogger::instance().useStdout();
    }

    // Enable in-memory ring buffer when requested.
    if (cfg.logRingEntries() > 0) {
        EvLogger::instance().enableRingBuffer(cfg.logRingEntries());
    }

    LOGI("EvApp: name=%s log-level=%s log-sink=%s reuse-port=%s",
         name_.c_str(),
         cfg.logLevel().c_str(),
         sink.c_str(),
         cfg.reusePort() ? "true" : "false");
}

EvApp::EvApp() {
    installDefaultSignals();
}

EvApp::EvApp(const EvConfig& cfg) {
    applyConfig(cfg);
    installDefaultSignals();
}

EvApp::~EvApp() {}

// ---------------------------------------------------------------------------
// main loop
// ---------------------------------------------------------------------------

void EvApp::run() {
    // Start the I/O thread pool before giving the subclass a chance to attach
    // acceptors / connectors to worker loops.
    if (pool_) {
        pool_->start();
    }

    onStart();
    running_.store(true);
    loop_.loop();
    running_.store(false);
    onStop();
}

void EvApp::quit() { loop_.quit(); }

bool EvApp::isRunning() const { return running_.load(); }

// ---------------------------------------------------------------------------
// application name
// ---------------------------------------------------------------------------

const std::string& EvApp::name() const { return name_; }

// ---------------------------------------------------------------------------
// timers
// ---------------------------------------------------------------------------

EvTimerId EvApp::runAfter(double delaySec, std::function<void()> cb) {
    return loop_.runAfter(delaySec, std::move(cb));
}

EvTimerId EvApp::runEvery(double intervalSec, std::function<void()> cb) {
    return loop_.runEvery(intervalSec, std::move(cb));
}

EvTimerId EvApp::runAt(EvTimestamp when, std::function<void()> cb) {
    return loop_.runAt(when, std::move(cb));
}

void EvApp::cancelTimer(EvTimerId id) {
    loop_.cancelTimer(id);
}

// ---------------------------------------------------------------------------
// signals
// ---------------------------------------------------------------------------

void EvApp::watchSignal(int signum) {
    EvSignalHandler::add(&loop_, signum, [this, signum]{ handleSignal(signum); });
}

void EvApp::ignoreSignal(int signum) {
    EvSignalHandler::ignore(signum);
}

void EvApp::removeSignal(int signum) {
    EvSignalHandler::remove(&loop_, signum);
}

void EvApp::handleSignal(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        LOGI("EvApp: signal %d received, quitting", signum);
        quit();
    }
    // SIGHUP and others: no-op; subclasses override as needed.
}

// ---------------------------------------------------------------------------
// cross-thread dispatch
// ---------------------------------------------------------------------------

void EvApp::runInLoop(std::function<void()> cb) {
    loop_.runInLoop(std::move(cb));
}

void EvApp::queueInLoop(std::function<void()> cb) {
    loop_.queueInLoop(std::move(cb));
}

// ---------------------------------------------------------------------------
// background tasks
// ---------------------------------------------------------------------------

void EvApp::runAsync(std::function<void()> task, std::function<void()> done) {
    std::thread([this, task, done]() {
        task();
        if (done) {
            loop_.queueInLoop(done);
        }
    }).detach();
}

// ---------------------------------------------------------------------------
// I/O thread pool
// ---------------------------------------------------------------------------

void EvApp::setThreadNum(int n) {
    threadNum_ = n;
    if (n > 0) {
        pool_.reset(new EvEventLoopPool(&loop_));
        pool_->setThreadNum(n);
    } else {
        pool_.reset();
    }
}

EvEventLoop* EvApp::nextLoop() {
    if (pool_ && pool_->started()) {
        return pool_->getNextLoop();
    }
    return &loop_;
}

// ---------------------------------------------------------------------------
// underlying loop
// ---------------------------------------------------------------------------

EvEventLoop* EvApp::loop() { return &loop_; }

}  // namespace framework
}  // namespace cppev
