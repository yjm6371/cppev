// ev_sock_addr.h — address-family-agnostic socket address value type
//
// EvSockAddr is a copyable value class that stores any socket address
// (IPv4, IPv6, UNIX domain) together with the socket domain and type needed
// to create the right socket.  It is the single authoritative description of
// "what to connect to", "what to listen on", or "what to send to".
//
// Typical usage:
//
//   EvSockAddr::ipv4("127.0.0.1", 9000)              // TCP/IPv4
//   EvSockAddr::ipv4("0.0.0.0",   9000, SOCK_DGRAM)  // UDP/IPv4 server
//   EvSockAddr::ipv6("::1",       9000)               // TCP/IPv6
//   EvSockAddr::ipv6("::",        9001, SOCK_DGRAM)   // UDP/IPv6 server
//   EvSockAddr::unixDomain("/tmp/myapp.sock")
//   EvSockAddr::unixDomain("/tmp/myapp.sock", SOCK_SEQPACKET)
//   EvSockAddr::ephemeral(AF_INET,  SOCK_DGRAM)       // UDP client (no bind)
//   EvSockAddr::ephemeral(AF_INET6, SOCK_DGRAM)       // UDP/IPv6 client
//
//   // Hostname (unresolved) — requires DNS before connect():
//   EvSockAddr::host("api.example.com", 443)          // needs DNS resolution
//   EvSockAddr::fromHostOrIp("api.example.com", 443)  // auto-detect
//   EvSockAddr::fromHostOrIp("192.168.1.1", 443)      // literal IP -> ipv4()
//
// The class does not open any fd; it is a pure data holder.
#pragma once

#include <cstdint>
#include <string>

#include <sys/socket.h>   // sockaddr, sockaddr_storage, socklen_t
#include <sys/un.h>       // sockaddr_un

namespace cppev {
namespace framework {

class EvSockAddr {
public:
    // -- Static factories -------------------------------------------------------

    // IPv4 address.  ip must be a dotted-decimal string ("127.0.0.1").
    // type defaults to SOCK_STREAM; pass SOCK_SEQPACKET when needed.
    static EvSockAddr ipv4(const std::string& ip, uint16_t port,
                           int type = SOCK_STREAM);

    // IPv6 address.  ip6 must be a colon-hex string ("::1", "fe80::1", etc.).
    static EvSockAddr ipv6(const std::string& ip6, uint16_t port,
                           int type = SOCK_STREAM);

    // UNIX domain socket.  path must fit in sockaddr_un::sun_path (max 107
    // characters on Linux).
    static EvSockAddr unixDomain(const std::string& path,
                                 int type = SOCK_STREAM);

    // Ephemeral (unbound) socket descriptor — for UDP clients that only
    // send datagrams and do not need a fixed local port.  addrLen() == 0
    // signals that no bind() should be performed.
    // domain: AF_INET or AF_INET6.  type: typically SOCK_DGRAM.
    static EvSockAddr ephemeral(int domain = AF_INET,
                                int type   = SOCK_DGRAM);

    // Unresolved hostname address — needsResolve() returns true.
    // EvTcpConnector calls EvDnsResolver automatically before connecting.
    // addr() and addrLen() must not be called on this kind of EvSockAddr.
    static EvSockAddr host(const std::string& hostname, uint16_t port,
                           int type = SOCK_STREAM);

    // If hostOrIp is a literal IPv4 or IPv6 string -> ipv4() / ipv6().
    // Otherwise treats it as a hostname -> host().
    // Use this factory when the caller accepts both IPs and hostnames.
    static EvSockAddr fromHostOrIp(const std::string& hostOrIp, uint16_t port,
                                   int type = SOCK_STREAM);

    // Returns true if hostOrIp is a literal IPv4 or IPv6 address string.
    static bool isLiteralIp(const std::string& hostOrIp);

    // -- Low-level accessors (for socket / bind / connect / accept) -------------
    // Asserts when needsResolve() is true; resolve the hostname first.
    const sockaddr* addr()    const;
    socklen_t       addrLen() const;

    // Domain (address family): AF_INET, AF_INET6, AF_UNIX.
    // AF_UNSPEC when needsResolve() is true (family determined after DNS).
    int domain() const;

    // Socket type: SOCK_STREAM, SOCK_SEQPACKET, SOCK_DGRAM, etc.
    int type() const;

    // Port number.  For resolved addresses extracted from the stored sockaddr;
    // for unresolved (needsResolve()) stored separately.  Returns 0 for
    // ephemeral and UNIX domain addresses.
    uint16_t port() const;

    // Returns true when the address carries a concrete bind target (i.e. not
    // an ephemeral descriptor and not an unresolved hostname).
    // EvUdpSocket uses this to decide whether to call bind() after socket creation.
    bool needsBind() const;

    // Returns true when this address holds an unresolved hostname that must be
    // passed through EvDnsResolver before connect() can be called.
    bool needsResolve() const;

    // The hostname to resolve.  Valid only when needsResolve() is true.
    const std::string& hostname() const;

    // -- Human-readable representation ------------------------------------------
    // AF_INET / AF_INET6  -> "ip:port"
    // AF_UNIX             -> "<unix:/path>"
    // unresolved hostname -> "hostname:port (unresolved)"
    std::string toDescription() const;

    // Constructs an EvSockAddr directly from a raw sockaddr_storage returned
    // by accept() or getaddrinfo().  type must be the socket type since
    // accept() does not convey that information.
    static EvSockAddr fromRaw(const sockaddr_storage& storage,
                              socklen_t addrLen, int type);

private:
    EvSockAddr() {}

    sockaddr_storage storage_   {};
    socklen_t        addrLen_   {0};
    int              domain_    {AF_INET};
    int              type_      {SOCK_STREAM};
    std::string      hostname_;
    uint16_t         port_      {0};
};

}  // namespace framework
}  // namespace cppev
