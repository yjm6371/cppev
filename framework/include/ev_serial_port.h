// ev_serial_port.h — non-blocking serial port (TTY) integrated with EvEventLoop
//
// EvSerialPort wraps a POSIX TTY device file descriptor and provides the same
// callback-based API as EvTcpConnection, making serial I/O a first-class
// citizen of the cppev event loop.
//
// Typical usage:
//
//   EvSerialConfig cfg;
//   cfg.baudRate = 115200;
//
//   auto port = EvSerialPort::open(loop, "/dev/ttyUSB0", cfg);
//   if (!port) { /* error opening device */ }
//
//   port->setMessageCallback([](auto p, auto& buf, auto ts) {
//       // echo back whatever was received
//       p->send(buf.peek(), buf.readableBytes());
//       buf.retrieveAll();
//   });
//   port->start();
//
// RS-485 half-duplex mode (Linux only):
//   Enable cfg.rs485Mode = true.  The kernel driver handles RTS direction
//   control automatically via the TIOCSRS485 ioctl.
//
// Testing without hardware:
//   Use socat to create a virtual serial pair:
//     socat -d -d pty,raw,echo=0 pty,raw,echo=0
//   Use the two PTY paths printed by socat as the device paths.
//
// Call in loop thread only — all methods must run on the owning loop thread,
// except send() which is thread-safe via runInLoop().
#pragma once

#include <ev_buffer.h>
#include <ev_channel.h>
#include <ev_event_loop.h>
#include <ev_timestamp.h>

#include <functional>
#include <memory>
#include <string>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// EvSerialConfig — terminal line settings
// ---------------------------------------------------------------------------

struct EvSerialConfig {
    // Baud rate.  Common values: 1200, 2400, 4800, 9600, 19200, 38400,
    // 57600, 115200, 230400, 460800, 921600.  Defaults to 9600.
    int baudRate {9600};

    // Number of data bits per character: 5, 6, 7, or 8.  Defaults to 8.
    int dataBits {8};

    // Parity: 'N' = none, 'E' = even, 'O' = odd.  Defaults to 'N'.
    char parity {'N'};

    // Number of stop bits: 1 or 2.  Defaults to 1.
    int stopBits {1};

    // Enable RTS/CTS hardware flow control.  Defaults to false.
    bool hardwareFlow {false};

    // Enable RS-485 half-duplex mode (Linux TIOCSRS485).
    // The kernel toggles RTS automatically around each transmission.
    // Requires a driver and UART that support TIOCSRS485.
    // Defaults to false.
    bool rs485Mode {false};

    // In RS-485 mode: true  → RTS is active-high (asserted HIGH while sending).
    //                 false → RTS is active-low  (asserted LOW  while sending).
    // Defaults to false (active-low, most common for RS-485 transceivers).
    bool rs485RtsActiveHigh {false};
};

// ---------------------------------------------------------------------------
// EvSerialPort
// ---------------------------------------------------------------------------

class EvSerialPort
    : public std::enable_shared_from_this<EvSerialPort> {
public:
    using SerialPtr = std::shared_ptr<EvSerialPort>;

    // Called when data arrives.  Consume bytes via buf.retrieve*().
    // Thread: loop thread.
    using MessageCallback = std::function<void(SerialPtr, EvBuffer&, EvTimestamp)>;

    // Called when the port is closed or encounters a fatal error.
    using CloseCallback = std::function<void(SerialPtr)>;

    // Called when the output buffer has been fully flushed.
    using WriteCompleteCallback = std::function<void(SerialPtr)>;

    // Opens the device, configures it according to cfg, and returns a new
    // EvSerialPort.  Returns nullptr and prints an error on failure (open,
    // isatty, or tcsetattr failed).
    // Call in loop thread only (or before start()).
    static SerialPtr open(EvEventLoop* loop,
                          const std::string& device,
                          const EvSerialConfig& cfg = EvSerialConfig());

    ~EvSerialPort();

    EvSerialPort(const EvSerialPort&)            = delete;
    EvSerialPort& operator=(const EvSerialPort&) = delete;

    void setMessageCallback(MessageCallback cb);
    void setCloseCallback(CloseCallback cb);
    void setWriteCompleteCallback(WriteCompleteCallback cb);

    // Registers the channel with the poller and begins receiving events.
    // Must be called exactly once, in the owning loop thread, after all
    // callbacks have been set.
    void start();

    // Queues data to be written to the port.  Thread-safe.
    void send(const char* data, size_t len);
    void send(const std::string& str);

    // Closes the port immediately, regardless of pending output.
    // Call in loop thread only.
    void forceClose();

    // -- State queries ----------------------------------------------------------
    bool               connected() const;
    const std::string& device()    const;
    int                fd()        const;
    EvEventLoop*       ownerLoop() const;

private:
    // Private constructor — use open() instead.
    EvSerialPort(EvEventLoop* loop, int fd, const std::string& device);

    void handleRead(EvTimestamp ts);
    void handleWrite();
    void handleClose();
    void handleError();

    void sendInLoop(const char* data, size_t len);

    EvEventLoop*               loop_;
    std::string                device_;
    int                        fd_;
    std::unique_ptr<EvChannel> channel_;
    EvBuffer                   inputBuf_;
    EvBuffer                   outputBuf_;
    bool                       connected_ {false};

    MessageCallback       messageCb_;
    CloseCallback         closeCb_;
    WriteCompleteCallback writeCompleteCb_;
};

}  // namespace framework
}  // namespace cppev
