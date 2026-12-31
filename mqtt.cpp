#include "mqtt.h"
#include "pico/sem.h"

static constexpr char SNTP_SERVER[] = "time.cloudflare.com";
static constexpr uint32_t SNTP_SYNC_TIMEOUT_MS = 20'000;
static constexpr uint32_t MQTT_CONNECT_TIMEOUT_MS = 15'000;
static constexpr uint32_t MQTT_SUBSCRIBE_TIMEOUT_MS = 5'000;
static constexpr uint16_t MQTT_KEEP_ALIVE_SECONDS = 30;

MqttService::MqttService()
{
    sem_init(&sntpDone, 0, 1);
    sem_init(&mqttDone, 0, 1);
    sem_init(&subscriptionDone, 0, 1);
}

MqttService &MqttService::getInstance()
{
    static MqttService instance;
    return instance;
}

err_t MqttService::startService()
{

    cyw43_arch_lwip_begin();
    const bool alreadyConnected = mqttClient != nullptr && mqtt_client_is_connected(mqttClient);
    cyw43_arch_lwip_end();

    if (alreadyConnected)
    {
        return ERR_OK;
    }

    const err_t sntpResult = waitForSntpSync();

    if (sntpResult != ERR_OK)
    {
        printf("SNTP synchronization failed (%d)\n", static_cast<int>(sntpResult));

        return sntpResult;
    }

    const err_t dnsResult = resolveBrokerAddress();

    if (dnsResult != ERR_OK)
    {
        printf("DNS resolution failed (%d)\n", static_cast<int>(dnsResult));

        return dnsResult;
    }

    cyw43_arch_lwip_begin();
    const int timeResult = mbedtls_platform_set_time(&MqttService::tlsTime);
    cyw43_arch_lwip_end();

    if (timeResult != 0)
    {
        return ERR_VAL;
    }

    const err_t mqttResult = connectMqttAndWait();

    if (mqttResult != ERR_OK)
    {
        printf("TLS/MQTT connection failed (%d)\n", static_cast<int>(mqttResult));
    }

    return mqttResult;
}

// SNTP
err_t MqttService::startSntp()
{

    cyw43_arch_lwip_begin();

    if (!sntp_enabled())
    {
        sem_reset(&sntpDone, 0);

        sntp_setoperatingmode(SNTP_OPMODE_POLL);
        sntp_setservername(0, SNTP_SERVER);

        sntpState = SntpState::Waiting;
        sntp_init();

        if (!sntp_enabled())
        {
            sntpState = SntpState::Disabled;

            cyw43_arch_lwip_end();
            return ERR_MEM;
        }
    }

    const SntpState state = sntpState;

    cyw43_arch_lwip_end();

    return state == SntpState::Enabled ? ERR_OK : ERR_INPROGRESS;
}

err_t MqttService::waitForSntpSync()
{
    const err_t result = startSntp();

    if (result != ERR_INPROGRESS)
    {
        return result;
    }

    if (!sem_acquire_timeout_ms(&sntpDone, SNTP_SYNC_TIMEOUT_MS))
    {
        return ERR_TIMEOUT;
    }

    return ERR_OK;
}

void MqttService::shutdownSntp()
{
    cyw43_arch_lwip_begin();

    sntp_stop();
    sntpState = SntpState::Disabled;

    cyw43_arch_lwip_end();
}

extern "C" void setTime(uint32_t seconds, uint32_t microseconds)
{
    MqttService &service = MqttService::getInstance();

    service.unixMicrosecondsAtSync =
        static_cast<uint64_t>(seconds) * 1'000'000 + microseconds;
    service.upTimeAtSync = time_us_64();

    if (service.sntpState == MqttService::SntpState::Waiting)
    {
        service.sntpState = MqttService::SntpState::Enabled;
        sem_release(&service.sntpDone);
    }
}

uint64_t MqttService::getCurrentTime() const
{
    return getCurrentTimeMilliseconds() / 1'000;
}

uint64_t MqttService::getCurrentTimeMilliseconds() const
{
    cyw43_arch_lwip_begin();

    uint64_t now = 0;
    if (sntpState == SntpState::Enabled)
    {
        const uint64_t elapsedUs = time_us_64() - upTimeAtSync;
        now = (unixMicrosecondsAtSync + elapsedUs) / 1'000;
    }

    cyw43_arch_lwip_end();

    return now;
}

// DNS

err_t MqttService::resolveBrokerAddress()
{
    cyw43_arch_lwip_begin();

    err_t result = ERR_INPROGRESS;
    if (dnsState == DnsState::Idle)
    {
        dnsState = DnsState::Waiting;
        result = dns_gethostbyname(
            EMQX_ADDRESS, &brokerAddress, &MqttService::onDnsResolved, this);

    dnsState = result == ERR_OK ? DnsState::Resolved : DnsState::Idle;
    }
    else if (dnsState == DnsState::Resolved)
    {
        result = ERR_OK;
    }
    else if (dnsState == DnsState::Failed)
    {
        dnsState = DnsState::Idle;
        result = ERR_VAL;
    }

    cyw43_arch_lwip_end();
    return result;
}

void MqttService::onDnsResolved(const char *, const ip_addr_t *address, void *context)
{
    MqttService &service = *static_cast<MqttService *>(context);

    if (address != nullptr)
    {
        service.brokerAddress = *address;
        service.dnsState = DnsState::Resolved;
    }
    else
    {
        service.dnsState = DnsState::Failed;
    }
}

// MQTT + TLS

mbedtls_time_t MqttService::tlsTime(mbedtls_time_t *out)
{

    const auto now = static_cast<mbedtls_time_t>(getInstance().getCurrentTime());
    if (out != nullptr)
    {
        *out = now;
    }

    return now;
}

err_t MqttService::connectMqttAndWait()
{

    cyw43_arch_lwip_begin();

    closeMqttSessionLocked();
    sem_reset(&mqttDone, 0);
    mqttStatus = MQTT_CONNECT_DISCONNECTED;

    const err_t result = startMqttConnectionLocked();
    if (result != ERR_OK)
    {
        closeMqttSessionLocked();
    }

    cyw43_arch_lwip_end();

    if (result != ERR_OK)
    {
        return result;
    }

    const bool signaled = sem_acquire_timeout_ms(&mqttDone, MQTT_CONNECT_TIMEOUT_MS);

    cyw43_arch_lwip_begin();

    const mqtt_connection_status_t status = mqttStatus;
    const bool accepted = signaled && status == MQTT_CONNECT_ACCEPTED;

    if (!accepted)
    {
        closeMqttSessionLocked();
    }

    cyw43_arch_lwip_end();

    if (accepted)
    {
        return ERR_OK;
    }

    if (!signaled || status == MQTT_CONNECT_TIMEOUT)
    {
        return ERR_TIMEOUT;
    }

    return ERR_CONN;
}

err_t MqttService::startMqttConnectionLocked()
{

    if (MQTT_CA_PEM[0] == '\0')
    {
        return ERR_ARG;
    }

    tlsConfig = altcp_tls_create_config_client(reinterpret_cast<const uint8_t *>(MQTT_CA_PEM), sizeof(MQTT_CA_PEM));

    if (tlsConfig == nullptr)
    {
        return ERR_VAL;
    }

    mqttClient = mqtt_client_new();
    if (mqttClient == nullptr)
    {
        return ERR_MEM;
    }

    char clientId[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(clientId, sizeof(clientId));

    mqtt_connect_client_info_t info{};
    info.client_id = clientId;
    info.client_user = MQTT_USER[0] == '\0' ? nullptr : MQTT_USER;
    info.client_pass = MQTT_PASSWORD[0] == '\0' ? nullptr : MQTT_PASSWORD;
    info.keep_alive =  MQTT_KEEP_ALIVE_SECONDS;
    info.tls_config = tlsConfig;

    const err_t result = mqtt_client_connect(mqttClient, &brokerAddress, EMQX_MQTT_PORT, &MqttService::onBrokerConnection, this, &info);

    if (result != ERR_OK)
    {
        return result;
    }

    mbedtls_ssl_context *ssl = static_cast<mbedtls_ssl_context *>(altcp_tls_context(mqttClient->conn));

    if (ssl == nullptr || mbedtls_ssl_set_hostname(ssl, EMQX_ADDRESS) != 0)
    {
        return ERR_VAL;
    }

    return ERR_OK;
}

void MqttService::closeMqttSessionLocked()
{

    if (mqttClient != nullptr)
    {
        mqtt_disconnect(mqttClient);
        mqtt_client_free(mqttClient);
        mqttClient = nullptr;
    }

    if (tlsConfig != nullptr)
    {
        altcp_tls_free_config(tlsConfig);
        tlsConfig = nullptr;
    }
}

void MqttService::onBrokerConnection(mqtt_client_t *, void *arg, mqtt_connection_status_t status)
{

    MqttService &service = *static_cast<MqttService *>(arg);

    service.mqttStatus = status;

    sem_release(&service.mqttDone);
}

err_t MqttService::subscribe(const char *topic, mqtt_incoming_publish_cb_t onPublish,
                             mqtt_incoming_data_cb_t onData, void *context)
{
    cyw43_arch_lwip_begin();
    err_t result = ERR_CONN;
    if (mqttClient != nullptr && mqtt_client_is_connected(mqttClient))
    {
        sem_reset(&subscriptionDone, 0);
        mqtt_set_inpub_callback(mqttClient, onPublish, onData, context);
        result = mqtt_subscribe(mqttClient, topic, 1, &MqttService::onSubscription, this);
    }
    cyw43_arch_lwip_end();
    if (result != ERR_OK)
    {
        return result;
    }
    if (!sem_acquire_timeout_ms(&subscriptionDone, MQTT_SUBSCRIBE_TIMEOUT_MS))
    {
        return ERR_TIMEOUT;
    }
    return subscriptionResult;
}

void MqttService::onSubscription(void *arg, err_t result)
{
    auto &service = *static_cast<MqttService *>(arg);
    service.subscriptionResult = result;
    sem_release(&service.subscriptionDone);
}

err_t MqttService::publish(const char *topic, const void *payload, uint16_t length, bool retain,
                           mqtt_request_cb_t onAck, void *context)
{

    if (topic == nullptr || topic[0] == '\0' || (payload == nullptr && length != 0))
    {
        return ERR_ARG;
    }

    cyw43_arch_lwip_begin();

    err_t publishResult = ERR_CONN;

    if (mqttClient != nullptr && mqtt_client_is_connected(mqttClient))
    {
        publishResult = mqtt_publish(mqttClient, topic, payload, length, 1, retain ? 1 : 0, onAck, context);
    }

    cyw43_arch_lwip_end();

    return publishResult;
}

bool MqttService::isConnected() const
{
    cyw43_arch_lwip_begin();
    const bool connected = mqttClient != nullptr && mqtt_client_is_connected(mqttClient);
    cyw43_arch_lwip_end();
    return connected;
}

void MqttService::disconnect()
{
    cyw43_arch_lwip_begin();
    closeMqttSessionLocked();

    // Let lwIP finish an outstanding lookup before starting another one.
    if (dnsState != DnsState::Waiting)
    {
        dnsState = DnsState::Idle;
    }

    cyw43_arch_lwip_end();
}