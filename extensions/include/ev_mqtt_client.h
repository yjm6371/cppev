// ev_mqtt_client.h — async MQTT client bridging libmosquitto and cppev
//
// EvMqttClient drives libmosquitto's non-threaded loop interface entirely
// through cppev's EvEventLoop/EvChannel so that MQTT I/O participates in the
// same epoll instance as all other network events.
//
// How it works
// ------------
// libmosquitto's non-threaded API exposes the underlying socket fd and
// requires the application to call the loop primitives when the fd becomes
// ready:
//
//   1. After mosquitto_connect_async() the socket fd is available via
//      mosquitto_socket().  EvMqttClient creates one EvChannel on that fd
//      and watches it for EPOLLIN (and EPOLLOUT when mosquitto_want_write()
//      is true).
//   2. When the EvChannel fires as readable: mosquitto_loop_read() is called.
//   3. When the EvChannel fires as writable: mosquitto_loop_write() is called.
//   4. A periodic 1-second timer calls mosquitto_loop_misc() to drive
//      keep-alive PINGREQ / PINGRESP and internal timeout handling.
//   5. After every mosquitto call that might enqueue outbound data the write
//      interest on the EvChannel is updated via updateWriteInterest().
//   6. When the socket fd changes after a reconnect the EvChannel is rebuilt
//      on the new fd.
//
// Auto-reconnect
// --------------
// When autoReconnect is enabled (default) and the broker disconnects,
// EvMqttClient schedules a delayed call to mosquitto_reconnect_async()
// using EvEventLoop::runAfter().  The delay grows exponentially up to
// reconnectMaxDelaySec and resets to reconnectInitDelaySec on success.
//
// Thread safety
// -------------
// publish(), subscribe(), and unsubscribe() are thread-safe: they dispatch
// via loop_->runInLoop() so the actual mosquitto call is always made on the
// loop thread.  All other methods must be called on the loop thread.
//
// Lifetime
// --------
// The EvEventLoop passed to the constructor must outlive this object.
#pragma once

#include <ev_event_loop.h>
#include <ev_timer_id.h>

#include <mosquitto.h>

#include <functional>
#include <memory>
#include <string>

// Forward-declare EvChannel to avoid pulling its header into user code.
namespace cppev {
class EvChannel;
}

namespace cppev {
namespace ext {

// TLS options for MQTT over TLS (port 8883 is conventional).
// All fields are optional; by default no TLS is used.
struct EvMqttTlsConfig {
    // Path to a CA certificate file (PEM format) for server verification.
    // If empty, no server certificate verification is performed when useTls
    // is true — acceptable only in development / test environments.
    std::string caFile;

    // Client certificate (PEM) for mutual TLS authentication.
    // Both certFile and keyFile must be set together.
    std::string certFile;
    std::string keyFile;

    // Set to false to skip server certificate verification.
    // Leave true (default) for production use.
    bool verifyPeer {true};
};

// Configuration for EvMqttClient.
struct EvMqttConfig {
    // Broker address (IP or hostname) and port.
    std::string host        {"localhost"};
    int         port        {1883};

    // MQTT keep-alive interval in seconds.
    int         keepalive   {60};

    // Client credentials (empty = no authentication).
    std::string username;
    std::string password;

    // When true a clean session is requested on each connect; the broker
    // discards any previous session state for this client ID.
    bool        cleanSession {true};

    // Last Will and Testament — sent by the broker when this client
    // disconnects unexpectedly.  Leave willTopic empty to disable.
    std::string willTopic;
    std::string willPayload;
    int         willQos     {0};
    bool        willRetain  {false};

    // TLS settings.  Leave caFile/certFile/keyFile empty to use plain MQTT.
    EvMqttTlsConfig tls;

    // Auto-reconnect after unexpected disconnection.
    bool   autoReconnect         {true};
    double reconnectInitDelaySec {2.0};
    double reconnectMaxDelaySec  {60.0};

    // Interval (seconds) at which mosquitto_loop_misc() is called for
    // keep-alive processing.  One second is recommended.
    double miscIntervalSec {1.0};
};

// Called on the loop thread when the MQTT connection is established.
//   sessionPresent — true when the broker has resumed a previous session
//                    (meaningful only when cleanSession is false).
using MqttConnectCallback = std::function<void(bool sessionPresent)>;

// Called on the loop thread when the connection is lost or closed.
//   rc — mosquitto reason code (0 = graceful disconnect, non-zero = error)
using MqttDisconnectCallback = std::function<void(int rc)>;

// Called on the loop thread for each incoming PUBLISH message.
using MqttMessageCallback =
    std::function<void(const std::string& topic,
                       const std::string& payload,
                       int qos, bool retain)>;

// Called on the loop thread when a QoS 1/2 publish is acknowledged.
//   mid — message ID returned by publish()
using MqttPublishCallback = std::function<void(int mid)>;

// Called on the loop thread when a SUBACK is received.
//   mid        — message ID returned by subscribe()
//   grantedQos — the QoS actually granted by the broker
using MqttSubscribeCallback = std::function<void(int mid, int grantedQos)>;


class EvMqttClient {
public:
    // clientId must be unique per broker.  Pass an empty string to let
    // libmosquitto generate a random ID (requires cleanSession = true).
    // loop must outlive this object.
    explicit EvMqttClient(EvEventLoop*          loop,
                          const std::string&    clientId,
                          const EvMqttConfig&   cfg = EvMqttConfig());
    ~EvMqttClient();

    EvMqttClient(const EvMqttClient&)            = delete;
    EvMqttClient& operator=(const EvMqttClient&) = delete;

    // Callback setters — call before connect().  All fire on the loop thread.
    void setConnectCallback(MqttConnectCallback cb);
    void setDisconnectCallback(MqttDisconnectCallback cb);
    void setMessageCallback(MqttMessageCallback cb);
    void setPublishCallback(MqttPublishCallback cb);     // optional
    void setSubscribeCallback(MqttSubscribeCallback cb); // optional

    // Initiates an asynchronous connection to the broker.
    // Call on the loop thread.
    void connect();

    // Sends a DISCONNECT packet and tears down the connection.
    // Auto-reconnect is suppressed after this call.
    // Call on the loop thread.
    void disconnect();

    // Publishes a message.  Returns the message ID (>0) on success, or -1 on
    // error.  For QoS 0 the mid is informational only.
    // Thread-safe.
    int publish(const std::string& topic,
                const std::string& payload,
                int qos = 0, bool retain = false);

    // Subscribes to a topic filter.  Returns the mid on success, or -1.
    // Thread-safe.
    int subscribe(const std::string& filter, int qos = 0);

    // Unsubscribes from a topic filter.  Returns the mid on success, or -1.
    // Thread-safe.
    int unsubscribe(const std::string& filter);

    // Returns true if the MQTT connection is currently established.
    // Call on the loop thread.
    bool connected() const { return connected_; }

private:
    // Static shims forwarded to member functions.
    static void cbConnect(struct mosquitto* mosq, void* obj, int rc);
    static void cbDisconnect(struct mosquitto* mosq, void* obj, int rc);
    static void cbMessage(struct mosquitto* mosq, void* obj,
                          const struct mosquitto_message* msg);
    static void cbPublish(struct mosquitto* mosq, void* obj, int mid);
    static void cbSubscribe(struct mosquitto* mosq, void* obj, int mid,
                            int qos_count, const int* granted_qos);

    // Loop thread handlers.
    void onConnect(int rc);
    void onDisconnect(int rc);
    void onMessage(const struct mosquitto_message* msg);
    void onPublish(int mid);
    void onSubscribe(int mid, int qos_count, const int* granted_qos);

    // EvChannel I/O callbacks.
    void onReadable();
    void onWritable();

    // Periodic misc-timer handler (keepalive, timeout tracking).
    void onMiscTimer();

    // Creates/replaces the EvChannel to track the current mosquitto socket.
    // Called once after connect_async and again after each reconnect when the
    // socket fd may have changed.
    void updateChannel();

    // Enables/disables EPOLLOUT on the channel based on mosquitto_want_write().
    void updateWriteInterest();

    // Applies exponential back-off and schedules mosquitto_reconnect_async().
    void scheduleReconnect();

    EvEventLoop*                    loop_;
    EvMqttConfig                    cfg_;
    struct mosquitto*               mosq_           {nullptr};

    // Current socket fd tracked by channel_; -1 when disconnected.
    int                             fd_             {-1};
    std::unique_ptr<EvChannel>      channel_;

    // Periodic timer for mosquitto_loop_misc().
    EvTimerId                       miscTimer_;

    // Delayed reconnect timer.
    EvTimerId                       reconnectTimer_;

    bool                            connected_      {false};
    bool                            stopping_       {false}; // disconnect() was called

    // Current auto-reconnect delay (grows exponentially).
    double                          currentDelay_   {0.0};

    MqttConnectCallback             connectCb_;
    MqttDisconnectCallback          disconnectCb_;
    MqttMessageCallback             messageCb_;
    MqttPublishCallback             publishCb_;
    MqttSubscribeCallback           subscribeCb_;
};

}  // namespace ext
}  // namespace cppev
