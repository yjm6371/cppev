#include <ev_serial_port.h>

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>

// RS-485 support is a Linux-specific extension; guard to keep the code
// portable to other POSIX targets (BSDs, macOS) where TIOCSRS485 is absent.
#ifdef __linux__
#include <linux/serial.h>
#endif

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

// Maps an integer baud rate to the POSIX speed_t constant.
// Returns B0 (invalid) when the rate is not recognised.
static speed_t baudToSpeed(int baud) {
    switch (baud) {
        case    50: return B50;
        case    75: return B75;
        case   110: return B110;
        case   134: return B134;
        case   150: return B150;
        case   200: return B200;
        case   300: return B300;
        case   600: return B600;
        case  1200: return B1200;
        case  1800: return B1800;
        case  2400: return B2400;
        case  4800: return B4800;
        case  9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
#ifdef B57600
        case  57600: return B57600;
#endif
#ifdef B115200
        case 115200: return B115200;
#endif
#ifdef B230400
        case 230400: return B230400;
#endif
#ifdef B460800
        case 460800: return B460800;
#endif
#ifdef B500000
        case 500000: return B500000;
#endif
#ifdef B576000
        case 576000: return B576000;
#endif
#ifdef B921600
        case 921600: return B921600;
#endif
#ifdef B1000000
        case 1000000: return B1000000;
#endif
#ifdef B1152000
        case 1152000: return B1152000;
#endif
#ifdef B1500000
        case 1500000: return B1500000;
#endif
#ifdef B2000000
        case 2000000: return B2000000;
#endif
        default:     return B0;
    }
}

// Applies cfg to an already-open fd.  Returns true on success.
static bool applyTermios(int fd, const EvSerialConfig& cfg) {
    speed_t speed = baudToSpeed(cfg.baudRate);
    if (speed == B0) {
        ::fprintf(stderr, "EvSerialPort: unsupported baud rate %d\n", cfg.baudRate);
        return false;
    }

    struct termios tio;
    if (::tcgetattr(fd, &tio) != 0) {
        ::perror("EvSerialPort: tcgetattr");
        return false;
    }

    // Raw mode: disable all line-discipline processing.
    ::cfmakeraw(&tio);

    // Baud rate.
    ::cfsetispeed(&tio, speed);
    ::cfsetospeed(&tio, speed);

    // Data bits.
    tio.c_cflag &= ~static_cast<tcflag_t>(CSIZE);
    switch (cfg.dataBits) {
        case 5: tio.c_cflag |= CS5; break;
        case 6: tio.c_cflag |= CS6; break;
        case 7: tio.c_cflag |= CS7; break;
        default:
        case 8: tio.c_cflag |= CS8; break;
    }

    // Parity.
    tio.c_cflag &= ~static_cast<tcflag_t>(PARENB | PARODD);
    if (cfg.parity == 'E' || cfg.parity == 'e') {
        tio.c_cflag |= PARENB;
    } else if (cfg.parity == 'O' || cfg.parity == 'o') {
        tio.c_cflag |= PARENB | PARODD;
    }
    // 'N' (none): PARENB already cleared above.

    // Stop bits.
    if (cfg.stopBits == 2) {
        tio.c_cflag |= CSTOPB;
    } else {
        tio.c_cflag &= ~static_cast<tcflag_t>(CSTOPB);
    }

    // Hardware flow control (RTS/CTS).
#ifdef CRTSCTS
    if (cfg.hardwareFlow) {
        tio.c_cflag |= CRTSCTS;
    } else {
        tio.c_cflag &= ~static_cast<tcflag_t>(CRTSCTS);
    }
#endif

    // Enable receiver; ignore modem control lines.
    tio.c_cflag |= CREAD | CLOCAL;

    // Non-blocking read: return immediately with whatever is available.
    tio.c_cc[VMIN]  = 0;
    tio.c_cc[VTIME] = 0;

    if (::tcsetattr(fd, TCSANOW, &tio) != 0) {
        ::perror("EvSerialPort: tcsetattr");
        return false;
    }

    return true;
}

// Enables RS-485 half-duplex mode via the Linux TIOCSRS485 ioctl.
// On platforms without TIOCSRS485 this is a no-op that returns true.
static bool applyRs485(int fd, const EvSerialConfig& cfg) {
#ifdef TIOCSRS485
    struct serial_rs485 rs485;
    ::memset(&rs485, 0, sizeof(rs485));
    rs485.flags |= SER_RS485_ENABLED;
    if (cfg.rs485RtsActiveHigh) {
        rs485.flags |= SER_RS485_RTS_ON_SEND;
    } else {
        rs485.flags |= SER_RS485_RTS_AFTER_SEND;
    }
    if (::ioctl(fd, TIOCSRS485, &rs485) < 0) {
        ::perror("EvSerialPort: TIOCSRS485");
        return false;
    }
    return true;
#else
    (void)fd;
    (void)cfg;
    ::fprintf(stderr, "EvSerialPort: RS-485 mode not supported on this platform\n");
    return false;
#endif
}

// ---------------------------------------------------------------------------
// EvSerialPort — static factory
// ---------------------------------------------------------------------------

EvSerialPort::SerialPtr EvSerialPort::open(EvEventLoop* loop,
                                           const std::string& device,
                                           const EvSerialConfig& cfg) {
    int fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        ::fprintf(stderr, "EvSerialPort: open '%s': %s\n",
                  device.c_str(), ::strerror(errno));
        return SerialPtr();
    }

    if (!::isatty(fd)) {
        ::fprintf(stderr, "EvSerialPort: '%s' is not a TTY\n", device.c_str());
        ::close(fd);
        return SerialPtr();
    }

    if (!applyTermios(fd, cfg)) {
        ::close(fd);
        return SerialPtr();
    }

    if (cfg.rs485Mode) {
        if (!applyRs485(fd, cfg)) {
            ::close(fd);
            return SerialPtr();
        }
    }

    // Shared pointer construction: constructor is private; use a helper struct
    // so make_shared can access it.
    struct MakeSharedHelper : public EvSerialPort {
        MakeSharedHelper(EvEventLoop* l, int f, const std::string& d)
            : EvSerialPort(l, f, d) {}
    };
    return std::make_shared<MakeSharedHelper>(loop, fd, device);
}

// ---------------------------------------------------------------------------
// EvSerialPort — construction / destruction
// ---------------------------------------------------------------------------

EvSerialPort::EvSerialPort(EvEventLoop* loop, int fd, const std::string& device)
    : loop_(loop)
    , device_(device)
    , fd_(fd)
    , channel_(new EvChannel(loop, fd))
{
    channel_->setReadCallback([this](EvTimestamp ts) { handleRead(ts); });
    channel_->setWriteCallback([this]() { handleWrite(); });
    channel_->setCloseCallback([this]() { handleClose(); });
    channel_->setErrorCallback([this]() { handleError(); });
}

EvSerialPort::~EvSerialPort() {
    // fd_ is closed here; the channel must already be removed (handleClose ran).
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

// ---------------------------------------------------------------------------
// EvSerialPort — callbacks
// ---------------------------------------------------------------------------

void EvSerialPort::setMessageCallback(MessageCallback cb) {
    messageCb_ = std::move(cb);
}

void EvSerialPort::setCloseCallback(CloseCallback cb) {
    closeCb_ = std::move(cb);
}

void EvSerialPort::setWriteCompleteCallback(WriteCompleteCallback cb) {
    writeCompleteCb_ = std::move(cb);
}

// ---------------------------------------------------------------------------
// EvSerialPort — lifecycle
// ---------------------------------------------------------------------------

void EvSerialPort::start() {
    assert(!connected_);
    connected_ = true;
    channel_->tie(shared_from_this());
    channel_->enableReading();
}

void EvSerialPort::forceClose() {
    if (connected_) {
        handleClose();
    }
}

// ---------------------------------------------------------------------------
// EvSerialPort — send (thread-safe)
// ---------------------------------------------------------------------------

void EvSerialPort::send(const std::string& str) {
    send(str.data(), str.size());
}

void EvSerialPort::send(const char* data, size_t len) {
    if (!connected_) {
        return;
    }
    if (loop_->isInLoopThread()) {
        sendInLoop(data, len);
    } else {
        std::string buf(data, len);
        loop_->runInLoop([this, buf]() {
            sendInLoop(buf.data(), buf.size());
        });
    }
}

void EvSerialPort::sendInLoop(const char* data, size_t len) {
    if (!connected_) {
        return;
    }

    ssize_t written = 0;

    // Attempt direct write if there is nothing already queued to maintain
    // ordering without an unnecessary roundtrip through epoll.
    if (!channel_->isWriting() && outputBuf_.readableBytes() == 0) {
        written = ::write(fd_, data, len);
        if (written < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                written = 0;
            } else {
                ::perror("EvSerialPort: write");
                handleError();
                return;
            }
        } else if (static_cast<size_t>(written) == len) {
            if (writeCompleteCb_) {
                std::shared_ptr<EvSerialPort> self = shared_from_this();
                loop_->queueInLoop([self]() {
                    if (self->writeCompleteCb_) {
                        self->writeCompleteCb_(self);
                    }
                });
            }
            return;
        }
    }

    size_t remaining = len - static_cast<size_t>(written);
    outputBuf_.append(data + written, remaining);
    if (!channel_->isWriting()) {
        channel_->enableWriting();
    }
}

// ---------------------------------------------------------------------------
// EvSerialPort — event handlers
// ---------------------------------------------------------------------------

void EvSerialPort::handleRead(EvTimestamp ts) {
    int savedErrno = 0;
    ssize_t n = inputBuf_.readFd(fd_, &savedErrno);
    if (n > 0) {
        if (messageCb_) {
            messageCb_(shared_from_this(), inputBuf_, ts);
        }
    } else if (n == 0) {
        // 0 bytes on a serial port typically indicates the device was closed
        // or removed; treat as an error.
        handleClose();
    } else {
        if (savedErrno != EAGAIN && savedErrno != EWOULDBLOCK) {
            // EIO often means the device (e.g. USB-serial adapter) was unplugged.
            errno = savedErrno;
            ::perror("EvSerialPort: read");
            handleError();
        }
    }
}

void EvSerialPort::handleWrite() {
    if (!channel_->isWriting()) {
        return;
    }
    ssize_t n = ::write(fd_, outputBuf_.peek(), outputBuf_.readableBytes());
    if (n > 0) {
        outputBuf_.retrieve(static_cast<size_t>(n));
        if (outputBuf_.readableBytes() == 0) {
            channel_->disableWriting();
            if (writeCompleteCb_) {
                std::shared_ptr<EvSerialPort> self = shared_from_this();
                loop_->queueInLoop([self]() {
                    if (self->writeCompleteCb_) {
                        self->writeCompleteCb_(self);
                    }
                });
            }
        }
    } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        ::perror("EvSerialPort: write");
        handleError();
    }
}

void EvSerialPort::handleClose() {
    if (!connected_) {
        return;
    }
    connected_ = false;
    channel_->disableAll();
    channel_->remove();
    if (closeCb_) {
        closeCb_(shared_from_this());
    }
}

void EvSerialPort::handleError() {
    handleClose();
}

// ---------------------------------------------------------------------------
// EvSerialPort — state queries
// ---------------------------------------------------------------------------

bool               EvSerialPort::connected() const { return connected_; }
const std::string& EvSerialPort::device()    const { return device_;    }
int                EvSerialPort::fd()        const { return fd_;        }
EvEventLoop*       EvSerialPort::ownerLoop() const { return loop_;      }

}  // namespace framework
}  // namespace cppev
