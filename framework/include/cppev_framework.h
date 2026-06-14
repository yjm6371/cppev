// cppev_framework.h — umbrella header for the framework layer public API
//
// Usage:
//   #include <cppev_framework.h>
//
// Pulls in the event-loop API (cppev_event.h) and all framework headers.
// For faster builds, include individual headers instead.
#pragma once

#include <cppev_event.h>

#include "ev_config.h"
#include "ev_logger.h"
#include "ev_daemon.h"
#include "ev_instance_lock.h"
#include "ev_sock_addr.h"
#include "ev_tcp_acceptor.h"
#include "ev_tcp_connection.h"
#include "ev_tcp_connector.h"
#include "ev_udp_socket.h"
#include "ev_serial_port.h"
#include "ev_dns_resolver.h"
#include "ev_http_server.h"
#include "ev_app.h"
