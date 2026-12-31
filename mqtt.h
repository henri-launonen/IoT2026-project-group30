#pragma once

#include <stdio.h>
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "lwip/altcp_tls.h"
#include "lwip/apps/mqtt.h"
#include "lwip/apps/mqtt_priv.h"
#include "lwip/apps/sntp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/ssl.h"
#include "creds.h"
#include <memory>
#include "pico/sem.h"

extern "C" void setTime(uint32_t seconds, uint32_t microseconds);

class MqttService
{
public:

    static MqttService &getInstance();
    err_t startService();
    err_t startSntp();
    err_t resolveBrokerAddress();
    bool isConnected() const;
    void disconnect();
    uint64_t getCurrentTime() const;
    uint64_t getCurrentTimeMilliseconds() const;
    err_t subscribe(const char *topic, mqtt_incoming_publish_cb_t onPublish,
                    mqtt_incoming_data_cb_t onData, void *context);
    err_t publish(const char *topic, const void *payload, uint16_t length, bool retain = true,
                  mqtt_request_cb_t onAck = nullptr, void *context = nullptr);

    MqttService(const MqttService &) = delete;
    MqttService &operator=(const MqttService &) = delete;
    MqttService(MqttService &&) = delete;
    MqttService &operator=(MqttService &&) = delete;

private:

    MqttService();
    ~MqttService() = default;

    // SNTP

    enum class SntpState
    {
        Disabled,
        Waiting,
        Enabled
    };

    SntpState sntpState = SntpState::Disabled;
    semaphore_t sntpDone;
    uint64_t unixMicrosecondsAtSync = 0;
    uint64_t upTimeAtSync = 0;

    err_t waitForSntpSync();
    void shutdownSntp();
    friend void setTime(uint32_t seconds, uint32_t microseconds);

    // DNS

    enum class DnsState
    {
        Idle,
        Waiting,
        Resolved,
        Failed
    };

    DnsState dnsState = DnsState::Idle;
    ip_addr_t brokerAddress{};

    
    static void onDnsResolved(const char *hostname, const ip_addr_t *address, void *context);

    // MQTT + TLS

    altcp_tls_config *tlsConfig = nullptr;
    mqtt_client_t *mqttClient = nullptr;
    semaphore_t mqttDone;
    mqtt_connection_status_t mqttStatus = MQTT_CONNECT_DISCONNECTED;
    semaphore_t subscriptionDone;
    err_t subscriptionResult = ERR_INPROGRESS;

    static mbedtls_time_t tlsTime(mbedtls_time_t *out);
    err_t connectMqttAndWait();
    err_t startMqttConnectionLocked();
    void closeMqttSessionLocked();
    static void onBrokerConnection(mqtt_client_t *, void *arg, mqtt_connection_status_t status);
    static void onSubscription(void *arg, err_t result);








};
