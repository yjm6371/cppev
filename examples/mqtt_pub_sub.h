// mqtt_pub_sub.h — MQTT publish/subscribe example built on EvMqttClient
//
// Demonstrates:
//   - Connecting to an MQTT broker with optional TLS and credentials
//   - Subscribing to a configurable topic filter
//   - Publishing a payload to a configurable topic every N seconds
//   - Auto-reconnect with exponential back-off
//   - Last Will and Testament
//
// Usage:
//   ./mqtt_pub_sub [options]
//
// Options:
//   --host=<addr>        Broker host (default: localhost)
//   --port=<n>           Broker port (default: 1883)
//   --client-id=<id>     MQTT client ID (default: cppev-example)
//   --username=<user>    Login username (default: empty)
//   --password=<pass>    Login password (default: empty)
//   --sub=<filter>       Subscribe topic filter (default: cppev/echo)
//   --pub=<topic>        Publish topic (default: cppev/hello)
//   --interval=<sec>     Publish interval in seconds (default: 5)
//   --ca=<file>          CA certificate file — enables TLS when set
//   --cert=<file>        Client certificate (mutual TLS)
//   --key=<file>         Client private key  (mutual TLS)
//   --no-verify          Skip server certificate verification
//
// Quick test with a local broker:
//   sudo apt install mosquitto mosquitto-clients
//   mosquitto &
//   ./mqtt_pub_sub
//   mosquitto_sub -t cppev/hello        # see published messages
//   mosquitto_pub -t cppev/echo -m hi   # send a message to the subscriber
#pragma once

#include <ev_app.h>
#include <ev_config.h>
#include <ev_mqtt_client.h>
#include <ev_timer_id.h>

#include <memory>
#include <string>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// MqttPubSubConfig
// ---------------------------------------------------------------------------

class MqttPubSubConfig : public framework::EvConfig {
public:
    const std::string& host()     const { return host_;     }
    int                port()     const { return port_;     }
    const std::string& clientId() const { return clientId_; }
    const std::string& username() const { return username_; }
    const std::string& password() const { return password_; }
    const std::string& subTopic() const { return subTopic_; }
    const std::string& pubTopic() const { return pubTopic_; }
    double             interval() const { return interval_; }
    const std::string& caFile()   const { return caFile_;   }
    const std::string& certFile() const { return certFile_; }
    const std::string& keyFile()  const { return keyFile_;  }
    bool               noVerify() const { return noVerify_; }

protected:
    void printUsage() const override {
        framework::EvConfig::printUsage();
        std::puts("  --host=ADDR       broker host              (default: localhost)");
        std::puts("  --port=N          broker port              (default: 1883)");
        std::puts("  --client-id=ID    MQTT client ID           (default: cppev-example)");
        std::puts("  --username=USER   login username           (default: empty)");
        std::puts("  --password=PASS   login password           (default: empty)");
        std::puts("  --sub=FILTER      subscribe topic filter   (default: cppev/echo)");
        std::puts("  --pub=TOPIC       publish topic            (default: cppev/hello)");
        std::puts("  --interval=SEC    publish interval seconds (default: 5)");
        std::puts("  --ca=FILE         CA certificate, enables TLS");
        std::puts("  --cert=FILE       client certificate (mTLS)");
        std::puts("  --key=FILE        client private key (mTLS)");
        std::puts("  --no-verify       skip server cert verification");
    }

    bool parseOption(const std::string& key,
                     const std::string& value) override {
        if (key == "host")      { host_     = value;                    return true; }
        if (key == "port")      { port_     = std::stoi(value);         return true; }
        if (key == "client-id") { clientId_ = value;                    return true; }
        if (key == "username")  { username_ = value;                    return true; }
        if (key == "password")  { password_ = value;                    return true; }
        if (key == "sub")       { subTopic_ = value;                    return true; }
        if (key == "pub")       { pubTopic_ = value;                    return true; }
        if (key == "interval")  { interval_ = std::stod(value);         return true; }
        if (key == "ca")        { caFile_   = value;                    return true; }
        if (key == "cert")      { certFile_ = value;                    return true; }
        if (key == "key")       { keyFile_  = value;                    return true; }
        if (key == "no-verify") { noVerify_ = (value != "false");       return true; }
        return framework::EvConfig::parseOption(key, value);
    }

private:
    std::string host_     {"localhost"};
    int         port_     {1883};
    std::string clientId_ {"cppev-example"};
    std::string username_;
    std::string password_;
    std::string subTopic_ {"cppev/echo"};
    std::string pubTopic_ {"cppev/hello"};
    double      interval_ {5.0};
    std::string caFile_;
    std::string certFile_;
    std::string keyFile_;
    bool        noVerify_ {false};
};

// ---------------------------------------------------------------------------
// MqttPubSubApp
// ---------------------------------------------------------------------------

class MqttPubSubApp : public framework::EvApp {
public:
    explicit MqttPubSubApp(const MqttPubSubConfig& cfg);
    ~MqttPubSubApp();

    MqttPubSubApp(const MqttPubSubApp&)            = delete;
    MqttPubSubApp& operator=(const MqttPubSubApp&) = delete;

protected:
    void onStart() override;
    void onStop()  override;

private:
    void onConnected(bool sessionPresent);
    void onDisconnected(int rc);
    void onMessage(const std::string& topic, const std::string& payload,
                   int qos, bool retain);
    void publishNext();

    MqttPubSubConfig                   cfg_;
    std::unique_ptr<ext::EvMqttClient> client_;
    EvTimerId                          pubTimer_;
    int                                pubCount_ {0};
};

}  // namespace example
}  // namespace cppev
