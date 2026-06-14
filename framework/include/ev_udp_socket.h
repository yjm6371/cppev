// ev_udp_socket.h — UDP socket wrapped around EvChannel
//
// Supports IPv4, IPv6, and UNIX-domain datagram sockets in both server mode
// (bind to an address, receive datagrams) and client mode (ephemeral port,
// send only or send-and-receive).
//
// Usage — IPv4 server mode:
//   EvUdpSocket udp(app.loop(), EvSockAddr::ipv4("0.0.0.0", 9001, SOCK_DGRAM));
//   udp.setRecvCallback([](const char* d, size_t n, const EvSockAddr& peer) {
//       // handle datagram from peer
//   });
//   udp.start();   // call in loop thread
//
// Usage — IPv6 server mode:
//   EvUdpSocket udp(app.loop(), EvSockAddr::ipv6("::", 9001, SOCK_DGRAM));
//
// Usage — client mode (send only, IPv4):
//   EvUdpSocket udp(app.loop(), EvSockAddr::ephemeral(AF_INET, SOCK_DGRAM));
//   udp.sendTo("hello", 5, EvSockAddr::ipv4("192.168.1.1", 9001, SOCK_DGRAM));
//
// call in loop thread only — all methods must run on the owning loop thread.
#pragma once

#include <ev_sock_addr.h>

#include <ev_channel.h>
#include <ev_event_loop.h>

#include <functional>
#include <memory>
#include <string>

namespace cppev {
namespace framework {

class EvUdpSocket {
public:
    // Called for each received datagram with its payload and sender address.
    using RecvCallback =
        std::function<void(const char* data, size_t len,
                           const EvSockAddr& peer)>;

    // addr describes the local bind address, address family, and socket type.
    // Use EvSockAddr::ephemeral() for a client-only socket that should not
    // be bound to a fixed port.
    explicit EvUdpSocket(EvEventLoop* loop, const EvSockAddr& addr);
    ~EvUdpSocket();

    EvUdpSocket(const EvUdpSocket&)            = delete;
    EvUdpSocket& operator=(const EvUdpSocket&) = delete;

    void setRecvCallback(RecvCallback cb);

    // Registers the channel for EPOLLIN and begins receiving datagrams.
    // Call in loop thread only.
    void start();

    // Sends a datagram to dest. Call in loop thread only.
    void sendTo(const char* data, size_t len, const EvSockAddr& dest);
    void sendTo(const std::string& str,       const EvSockAddr& dest);

private:
    void handleRead();

    static int createSocket(const EvSockAddr& addr);

    EvEventLoop*               loop_;
    EvSockAddr                 localAddr_;
    int                        fd_;
    std::unique_ptr<EvChannel> channel_;
    RecvCallback               recvCb_;
};

}  // namespace framework
}  // namespace cppev
