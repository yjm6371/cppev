#include "mqtt_pub_sub.h"

#include <ev_logger.h>

#include <cstdio>

namespace cppev {
namespace example {

MqttPubSubApp::MqttPubSubApp(const MqttPubSubConfig& cfg)
    : framework::EvApp(cfg)
    , cfg_(cfg)
{}

MqttPubSubApp::~MqttPubSubApp() {}

void MqttPubSubApp::onStart() {
    ext::EvMqttConfig mqCfg;
    mqCfg.host        = cfg_.host();
    mqCfg.port        = cfg_.port();
    mqCfg.keepalive   = 60;
    mqCfg.username    = cfg_.username();
    mqCfg.password    = cfg_.password();
    mqCfg.cleanSession = true;
    mqCfg.autoReconnect         = true;
    mqCfg.reconnectInitDelaySec = 2.0;
    mqCfg.reconnectMaxDelaySec  = 60.0;

    // Last Will — the broker publishes this when we disconnect unexpectedly.
    mqCfg.willTopic   = cfg_.pubTopic() + "/lwt";
    mqCfg.willPayload = "offline";
    mqCfg.willQos     = 0;
    mqCfg.willRetain  = true;

    // TLS — only when a CA file is provided.
    if (!cfg_.caFile().empty()) {
        mqCfg.tls.caFile     = cfg_.caFile();
        mqCfg.tls.certFile   = cfg_.certFile();
        mqCfg.tls.keyFile    = cfg_.keyFile();
        mqCfg.tls.verifyPeer = !cfg_.noVerify();
    }

    client_.reset(new ext::EvMqttClient(loop(), cfg_.clientId(), mqCfg));

    MqttPubSubApp* self = this;

    client_->setConnectCallback([self](bool sessionPresent) {
        self->onConnected(sessionPresent);
    });

    client_->setDisconnectCallback([self](int rc) {
        self->onDisconnected(rc);
    });

    client_->setMessageCallback(
        [self](const std::string& topic, const std::string& payload,
               int qos, bool retain) {
            self->onMessage(topic, payload, qos, retain);
        });

    client_->connect();

    LOGI("MqttPubSubApp: connecting to %s:%d client_id=%s",
         cfg_.host().c_str(), cfg_.port(), cfg_.clientId().c_str());
    LOGI("  subscribe filter : %s", cfg_.subTopic().c_str());
    LOGI("  publish topic    : %s", cfg_.pubTopic().c_str());
    LOGI("  publish interval : %.0f s", cfg_.interval());
}

void MqttPubSubApp::onStop() {
    loop()->cancelTimer(pubTimer_);

    if (client_) {
        client_->disconnect();
    }
    client_.reset();

    LOGI("MqttPubSubApp: stopped  published=%d", pubCount_);
}

void MqttPubSubApp::onConnected(bool /*sessionPresent*/) {
    LOGI("MqttPubSubApp: connected — subscribing to '%s'",
         cfg_.subTopic().c_str());
    client_->subscribe(cfg_.subTopic(), 1);

    // Start periodic publish timer after first successful connection.
    if (!pubTimer_.isValid()) {
        MqttPubSubApp* self = this;
        pubTimer_ = loop()->runEvery(cfg_.interval(), [self]() {
            self->publishNext();
        });
        // Publish immediately on first connect too.
        publishNext();
    }
}

void MqttPubSubApp::onDisconnected(int rc) {
    if (rc == 0) {
        LOGI("MqttPubSubApp: disconnected gracefully");
    } else {
        LOGW("MqttPubSubApp: disconnected rc=%d — will reconnect", rc);
    }
}

void MqttPubSubApp::onMessage(const std::string& topic,
                               const std::string& payload,
                               int qos, bool retain) {
    LOGI("MqttPubSubApp: RECV topic='%s' qos=%d retain=%d payload='%s'",
         topic.c_str(), qos, static_cast<int>(retain), payload.c_str());
}

void MqttPubSubApp::publishNext() {
    if (!client_->connected()) {
        return;
    }
    ++pubCount_;

    char buf[64];
    std::snprintf(buf, sizeof(buf), "hello from cppev #%d", pubCount_);
    std::string payload(buf);

    client_->publish(cfg_.pubTopic(), payload, 0, false);
    LOGI("MqttPubSubApp: SENT  topic='%s' payload='%s'",
         cfg_.pubTopic().c_str(), payload.c_str());
}

}  // namespace example
}  // namespace cppev

int main(int argc, char* argv[]) {
    cppev::example::MqttPubSubConfig cfg;
    cfg.parse(argc, argv);

    cppev::example::MqttPubSubApp app(cfg);
    app.run();
    return 0;
}
