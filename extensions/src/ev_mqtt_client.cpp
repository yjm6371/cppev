// ev_mqtt_client.cpp — EvMqttClient implementation
#include "ev_mqtt_client.h"

#include <ev_channel.h>
#include <ev_event_loop.h>
#include <ev_timer_id.h>

#include <cassert>
#include <cstring>
#include <string>

namespace cppev {
namespace ext {

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

EvMqttClient::EvMqttClient(EvEventLoop*        loop,
                           const std::string&  clientId,
                           const EvMqttConfig& cfg)
    : loop_(loop)
    , cfg_(cfg)
    , currentDelay_(cfg.reconnectInitDelaySec)
{
    mosquitto_lib_init();

    const char* id = clientId.empty() ? nullptr : clientId.c_str();
    mosq_ = mosquitto_new(id, cfg_.cleanSession, this);
    assert(mosq_ != nullptr);

    // Register static shims.
    mosquitto_connect_callback_set(mosq_,   EvMqttClient::cbConnect);
    mosquitto_disconnect_callback_set(mosq_, EvMqttClient::cbDisconnect);
    mosquitto_message_callback_set(mosq_,   EvMqttClient::cbMessage);
    mosquitto_publish_callback_set(mosq_,   EvMqttClient::cbPublish);
    mosquitto_subscribe_callback_set(mosq_, EvMqttClient::cbSubscribe);

    // Credentials.
    if (!cfg_.username.empty()) {
        mosquitto_username_pw_set(mosq_,
                                  cfg_.username.c_str(),
                                  cfg_.password.empty() ? nullptr : cfg_.password.c_str());
    }

    // Last Will and Testament.
    if (!cfg_.willTopic.empty()) {
        mosquitto_will_set(mosq_,
                           cfg_.willTopic.c_str(),
                           static_cast<int>(cfg_.willPayload.size()),
                           cfg_.willPayload.c_str(),
                           cfg_.willQos,
                           cfg_.willRetain);
    }

    // TLS — applied only when a CA file is provided.
    if (!cfg_.tls.caFile.empty()) {
        const char* certFile = cfg_.tls.certFile.empty() ? nullptr : cfg_.tls.certFile.c_str();
        const char* keyFile  = cfg_.tls.keyFile.empty()  ? nullptr : cfg_.tls.keyFile.c_str();
        mosquitto_tls_set(mosq_,
                          cfg_.tls.caFile.c_str(),
                          nullptr,   // capath — use caFile instead
                          certFile,
                          keyFile,
                          nullptr);  // pw_callback — no encrypted key passphrase
        int verifyPeer = cfg_.tls.verifyPeer ? 1 : 0;
        mosquitto_tls_opts_set(mosq_, verifyPeer, nullptr, nullptr);
    }
}

EvMqttClient::~EvMqttClient() {
    loop_->cancelTimer(miscTimer_);
    loop_->cancelTimer(reconnectTimer_);

    if (channel_) {
        channel_->disableAll();
        channel_->remove();
        channel_.reset();
    }

    if (mosq_) {
        mosquitto_destroy(mosq_);
        mosq_ = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Callback setters
// ---------------------------------------------------------------------------

void EvMqttClient::setConnectCallback(MqttConnectCallback cb) {
    connectCb_ = std::move(cb);
}

void EvMqttClient::setDisconnectCallback(MqttDisconnectCallback cb) {
    disconnectCb_ = std::move(cb);
}

void EvMqttClient::setMessageCallback(MqttMessageCallback cb) {
    messageCb_ = std::move(cb);
}

void EvMqttClient::setPublishCallback(MqttPublishCallback cb) {
    publishCb_ = std::move(cb);
}

void EvMqttClient::setSubscribeCallback(MqttSubscribeCallback cb) {
    subscribeCb_ = std::move(cb);
}

// ---------------------------------------------------------------------------
// connect / disconnect
// ---------------------------------------------------------------------------

void EvMqttClient::connect() {
    stopping_ = false;
    currentDelay_ = cfg_.reconnectInitDelaySec;

    int rc = mosquitto_connect_async(mosq_,
                                     cfg_.host.c_str(),
                                     cfg_.port,
                                     cfg_.keepalive);
    if (rc != MOSQ_ERR_SUCCESS) {
        // Fire disconnectCb_ so callers know the attempt failed.
        if (disconnectCb_) {
            disconnectCb_(rc);
        }
        if (cfg_.autoReconnect) {
            scheduleReconnect();
        }
        return;
    }

    updateChannel();

    // Start periodic misc timer to drive keep-alive processing.
    if (!miscTimer_.isValid()) {
        EvMqttClient* self = this;
        miscTimer_ = loop_->runEvery(cfg_.miscIntervalSec, [self]() {
            self->onMiscTimer();
        });
    }
}

void EvMqttClient::disconnect() {
    stopping_ = true;
    loop_->cancelTimer(reconnectTimer_);

    mosquitto_disconnect(mosq_);
    // The actual channel teardown happens in onDisconnect() when the broker
    // acknowledges the DISCONNECT or the socket closes.
}

// ---------------------------------------------------------------------------
// publish / subscribe / unsubscribe — thread-safe
// ---------------------------------------------------------------------------

int EvMqttClient::publish(const std::string& topic,
                           const std::string& payload,
                           int qos, bool retain) {
    // Capture what we need by value for cross-thread dispatch.
    std::string t = topic;
    std::string p = payload;
    EvMqttClient* self = this;

    int mid = -1;
    // If already on the loop thread, call immediately; otherwise dispatch.
    // We use a simple approach: always queue to avoid re-entrancy issues.
    loop_->runInLoop([self, t, p, qos, retain]() {
        int m = 0;
        mosquitto_publish(self->mosq_,
                          &m,
                          t.c_str(),
                          static_cast<int>(p.size()),
                          p.c_str(),
                          qos,
                          retain);
        self->updateWriteInterest();
    });
    (void)mid;
    return 0; // mid is not available synchronously in this dispatch model
}

int EvMqttClient::subscribe(const std::string& filter, int qos) {
    std::string f = filter;
    EvMqttClient* self = this;
    loop_->runInLoop([self, f, qos]() {
        int mid = 0;
        mosquitto_subscribe(self->mosq_, &mid, f.c_str(), qos);
        self->updateWriteInterest();
    });
    return 0;
}

int EvMqttClient::unsubscribe(const std::string& filter) {
    std::string f = filter;
    EvMqttClient* self = this;
    loop_->runInLoop([self, f]() {
        int mid = 0;
        mosquitto_unsubscribe(self->mosq_, &mid, f.c_str());
        self->updateWriteInterest();
    });
    return 0;
}

// ---------------------------------------------------------------------------
// EvChannel I/O callbacks — all called on the loop thread
// ---------------------------------------------------------------------------

void EvMqttClient::onReadable() {
    mosquitto_loop_read(mosq_, 1);
    updateWriteInterest();
}

void EvMqttClient::onWritable() {
    mosquitto_loop_write(mosq_, 1);
    updateWriteInterest();
}

void EvMqttClient::onMiscTimer() {
    if (mosq_ == nullptr) {
        return;
    }
    mosquitto_loop_misc(mosq_);
    updateWriteInterest();
}

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

void EvMqttClient::updateChannel() {
    int newFd = mosquitto_socket(mosq_);
    if (newFd < 0) {
        // Socket not yet available (e.g., async connect still resolving).
        return;
    }

    if (newFd == fd_ && channel_) {
        // Same fd, just make sure read interest is active.
        if (!channel_->isReading()) {
            channel_->enableReading();
        }
        updateWriteInterest();
        return;
    }

    // Fd has changed (new socket after reconnect) — tear down old channel first.
    if (channel_) {
        channel_->disableAll();
        channel_->remove();
        channel_.reset();
    }

    fd_ = newFd;
    channel_.reset(new EvChannel(loop_, fd_));

    EvMqttClient* self = this;
    channel_->setReadCallback([self](EvTimestamp) { self->onReadable(); });
    channel_->setWriteCallback([self]() { self->onWritable(); });

    channel_->enableReading();
    updateWriteInterest();
}

void EvMqttClient::updateWriteInterest() {
    if (!channel_) {
        return;
    }
    if (mosquitto_want_write(mosq_)) {
        if (!channel_->isWriting()) {
            channel_->enableWriting();
        }
    } else {
        if (channel_->isWriting()) {
            channel_->disableWriting();
        }
    }
}

void EvMqttClient::scheduleReconnect() {
    double delay = currentDelay_;
    // Grow delay exponentially for the next attempt.
    currentDelay_ = currentDelay_ * 2.0;
    if (currentDelay_ > cfg_.reconnectMaxDelaySec) {
        currentDelay_ = cfg_.reconnectMaxDelaySec;
    }

    EvMqttClient* self = this;
    reconnectTimer_ = loop_->runAfter(delay, [self]() {
        if (self->stopping_) {
            return;
        }
        int rc = mosquitto_reconnect_async(self->mosq_);
        if (rc != MOSQ_ERR_SUCCESS) {
            // Failed to initiate — try again later.
            self->scheduleReconnect();
            return;
        }
        self->updateChannel();
    });
}

// ---------------------------------------------------------------------------
// Static shims — libmosquitto requires plain function pointers
// ---------------------------------------------------------------------------

void EvMqttClient::cbConnect(struct mosquitto* /*mosq*/, void* obj, int rc) {
    static_cast<EvMqttClient*>(obj)->onConnect(rc);
}

void EvMqttClient::cbDisconnect(struct mosquitto* /*mosq*/, void* obj, int rc) {
    static_cast<EvMqttClient*>(obj)->onDisconnect(rc);
}

void EvMqttClient::cbMessage(struct mosquitto* /*mosq*/, void* obj,
                              const struct mosquitto_message* msg) {
    static_cast<EvMqttClient*>(obj)->onMessage(msg);
}

void EvMqttClient::cbPublish(struct mosquitto* /*mosq*/, void* obj, int mid) {
    static_cast<EvMqttClient*>(obj)->onPublish(mid);
}

void EvMqttClient::cbSubscribe(struct mosquitto* /*mosq*/, void* obj, int mid,
                                int qos_count, const int* granted_qos) {
    static_cast<EvMqttClient*>(obj)->onSubscribe(mid, qos_count, granted_qos);
}

// ---------------------------------------------------------------------------
// Member-level event handlers
// ---------------------------------------------------------------------------

void EvMqttClient::onConnect(int rc) {
    if (rc == 0) {
        connected_ = true;
        // Reset reconnect delay on successful connection.
        currentDelay_ = cfg_.reconnectInitDelaySec;
        if (connectCb_) {
            // MQTT 3.1.1 session-present flag is not exposed by the v3 callback.
            // Pass false as a safe default; callers requiring session-present
            // should use MQTT 5 (not implemented here).
            connectCb_(false);
        }
    } else {
        // Connection refused by broker (e.g. bad credentials, protocol error).
        if (disconnectCb_) {
            disconnectCb_(rc);
        }
        if (!stopping_ && cfg_.autoReconnect) {
            scheduleReconnect();
        }
    }
}

void EvMqttClient::onDisconnect(int rc) {
    connected_ = false;

    // Tear down the channel: the underlying socket is now closed.
    if (channel_) {
        channel_->disableAll();
        channel_->remove();
        channel_.reset();
    }
    fd_ = -1;

    if (disconnectCb_) {
        disconnectCb_(rc);
    }

    if (!stopping_ && cfg_.autoReconnect) {
        scheduleReconnect();
    }
}

void EvMqttClient::onMessage(const struct mosquitto_message* msg) {
    if (!messageCb_) {
        return;
    }
    std::string topic(msg->topic ? msg->topic : "");
    std::string payload(static_cast<const char*>(msg->payload),
                        static_cast<size_t>(msg->payloadlen));
    messageCb_(topic, payload, msg->qos, msg->retain);
}

void EvMqttClient::onPublish(int mid) {
    if (publishCb_) {
        publishCb_(mid);
    }
}

void EvMqttClient::onSubscribe(int mid, int qos_count, const int* granted_qos) {
    if (subscribeCb_ && qos_count > 0) {
        subscribeCb_(mid, granted_qos[0]);
    }
}

}  // namespace ext
}  // namespace cppev
