#include <ev_sock_addr.h>

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <arpa/inet.h>    // inet_pton, inet_ntop, ntohs
#include <netinet/in.h>   // sockaddr_in, sockaddr_in6, INET6_ADDRSTRLEN

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// IPv4
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::ipv4(const std::string& ip, uint16_t port, int type) {
    EvSockAddr sa;
    sa.domain_ = AF_INET;
    sa.type_   = type;

    sockaddr_in* sin = reinterpret_cast<sockaddr_in*>(&sa.storage_);
    ::memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_port   = htons(port);

    if (::inet_pton(AF_INET, ip.c_str(), &sin->sin_addr) <= 0) {
        ::fprintf(stderr, "EvSockAddr::ipv4: invalid address '%s'\n",
                  ip.c_str());
        ::abort();
    }

    sa.addrLen_ = static_cast<socklen_t>(sizeof(*sin));
    return sa;
}

// ---------------------------------------------------------------------------
// IPv6
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::ipv6(const std::string& ip6, uint16_t port, int type) {
    EvSockAddr sa;
    sa.domain_ = AF_INET6;
    sa.type_   = type;

    sockaddr_in6* sin6 = reinterpret_cast<sockaddr_in6*>(&sa.storage_);
    ::memset(sin6, 0, sizeof(*sin6));
    sin6->sin6_family = AF_INET6;
    sin6->sin6_port   = htons(port);

    if (::inet_pton(AF_INET6, ip6.c_str(), &sin6->sin6_addr) <= 0) {
        ::fprintf(stderr, "EvSockAddr::ipv6: invalid address '%s'\n",
                  ip6.c_str());
        ::abort();
    }

    sa.addrLen_ = static_cast<socklen_t>(sizeof(*sin6));
    return sa;
}

// ---------------------------------------------------------------------------
// UNIX domain
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::unixDomain(const std::string& path, int type) {
    EvSockAddr sa;
    sa.domain_ = AF_UNIX;
    sa.type_   = type;

    sockaddr_un* sun = reinterpret_cast<sockaddr_un*>(&sa.storage_);
    ::memset(sun, 0, sizeof(*sun));
    sun->sun_family = AF_UNIX;

    if (path.size() >= sizeof(sun->sun_path)) {
        ::fprintf(stderr, "EvSockAddr::unixDomain: path too long (%zu bytes)\n",
                  path.size());
        ::abort();
    }
    ::strncpy(sun->sun_path, path.c_str(), sizeof(sun->sun_path) - 1);

    // offsetof(sockaddr_un, sun_path) + path length + NUL terminator
    sa.addrLen_ = static_cast<socklen_t>(
        offsetof(sockaddr_un, sun_path) + path.size() + 1);
    return sa;
}

// ---------------------------------------------------------------------------
// ephemeral — no-bind descriptor for UDP clients
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::ephemeral(int domain, int type) {
    EvSockAddr sa;
    sa.domain_  = domain;
    sa.type_    = type;
    sa.addrLen_ = 0;   // signals: do not call bind()
    return sa;
}

// ---------------------------------------------------------------------------
// host — unresolved hostname, requires DNS resolution before connect()
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::host(const std::string& hostname, uint16_t port, int type) {
    EvSockAddr sa;
    sa.domain_   = AF_UNSPEC;
    sa.type_     = type;
    sa.addrLen_  = 0;
    sa.hostname_ = hostname;
    sa.port_     = port;
    return sa;
}

// ---------------------------------------------------------------------------
// fromHostOrIp — auto-detect literal IP vs hostname
// ---------------------------------------------------------------------------

bool EvSockAddr::isLiteralIp(const std::string& hostOrIp) {
    unsigned char buf[sizeof(in6_addr)];
    return ::inet_pton(AF_INET,  hostOrIp.c_str(), buf) == 1 ||
           ::inet_pton(AF_INET6, hostOrIp.c_str(), buf) == 1;
}

EvSockAddr EvSockAddr::fromHostOrIp(const std::string& hostOrIp, uint16_t port, int type) {
    unsigned char buf[sizeof(in6_addr)];
    if (::inet_pton(AF_INET, hostOrIp.c_str(), buf) == 1) {
        return ipv4(hostOrIp, port, type);
    }
    if (::inet_pton(AF_INET6, hostOrIp.c_str(), buf) == 1) {
        return ipv6(hostOrIp, port, type);
    }
    return host(hostOrIp, port, type);
}

// ---------------------------------------------------------------------------
// fromRaw — reconstruct from accept()/recvfrom()/getaddrinfo() sockaddr_storage
// ---------------------------------------------------------------------------

EvSockAddr EvSockAddr::fromRaw(const sockaddr_storage& storage,
                               socklen_t addrLen, int type) {
    EvSockAddr sa;
    sa.storage_ = storage;
    sa.addrLen_ = addrLen;
    sa.domain_  = static_cast<int>(
        reinterpret_cast<const sockaddr*>(&storage)->sa_family);
    sa.type_    = type;
    return sa;
}

// ---------------------------------------------------------------------------
// Accessors
// ---------------------------------------------------------------------------

const sockaddr* EvSockAddr::addr() const {
    assert(!needsResolve() && "addr() called on unresolved hostname EvSockAddr");
    return reinterpret_cast<const sockaddr*>(&storage_);
}

socklen_t EvSockAddr::addrLen() const {
    assert(!needsResolve() && "addrLen() called on unresolved hostname EvSockAddr");
    return addrLen_;
}

int      EvSockAddr::domain() const { return domain_; }
int      EvSockAddr::type()   const { return type_;   }

uint16_t EvSockAddr::port() const {
    if (needsResolve()) {
        return port_;
    }
    if (domain_ == AF_INET) {
        const sockaddr_in* sin =
            reinterpret_cast<const sockaddr_in*>(&storage_);
        return ntohs(sin->sin_port);
    }
    if (domain_ == AF_INET6) {
        const sockaddr_in6* sin6 =
            reinterpret_cast<const sockaddr_in6*>(&storage_);
        return ntohs(sin6->sin6_port);
    }
    return 0;
}

bool EvSockAddr::needsBind()    const { return addrLen_ > 0; }
bool EvSockAddr::needsResolve() const { return !hostname_.empty(); }

const std::string& EvSockAddr::hostname() const { return hostname_; }

// ---------------------------------------------------------------------------
// Human-readable description
// ---------------------------------------------------------------------------

std::string EvSockAddr::toDescription() const {
    if (needsResolve()) {
        char buf[512];
        ::snprintf(buf, sizeof(buf), "%s:%u (unresolved)", hostname_.c_str(), port_);
        return std::string(buf);
    }
    if (!needsBind()) {
        return "<ephemeral>";
    }
    char buf[256];
    if (domain_ == AF_INET) {
        const sockaddr_in* sin =
            reinterpret_cast<const sockaddr_in*>(&storage_);
        char ip[INET_ADDRSTRLEN] = {};
        ::inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
        ::snprintf(buf, sizeof(buf), "%s:%u", ip,
                   static_cast<unsigned>(ntohs(sin->sin_port)));
    } else if (domain_ == AF_INET6) {
        const sockaddr_in6* sin6 =
            reinterpret_cast<const sockaddr_in6*>(&storage_);
        char ip6[INET6_ADDRSTRLEN] = {};
        ::inet_ntop(AF_INET6, &sin6->sin6_addr, ip6, sizeof(ip6));
        ::snprintf(buf, sizeof(buf), "[%s]:%u", ip6,
                   static_cast<unsigned>(ntohs(sin6->sin6_port)));
    } else {
        const sockaddr_un* sun =
            reinterpret_cast<const sockaddr_un*>(&storage_);
        ::snprintf(buf, sizeof(buf), "<unix:%s>", sun->sun_path);
    }
    return std::string(buf);
}

}  // namespace framework
}  // namespace cppev
