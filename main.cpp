#include <stdio.h>
#include <inttypes.h>
#include "pico/stdlib.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "hardware/clocks.h"
#include "pico/cyw43_arch.h"
#include "creds.h"
#include "mqtt.h"
#include <stddef.h>
#include <stdio.h>
#include "measure.h"
#include "utils.h"
#include "benchmark.h"
#include "hardware/sync.h"

static constexpr uint32_t PUBLISH_MEASUREMENT_INTERVAL_IN_SECONDS = 15;
static constexpr uint32_t PUBLISH_HEARTBEAT_INTERVAL_IN_SECONDS = 10;
static constexpr uint32_t CONNECTION_RETRY_MS = 5'000;
static constexpr uint32_t CONNECTION_POLL_MS = 250;
static constexpr uint32_t WIFI_JOIN_TIMEOUT_MS = 15'000;
static constexpr uint32_t ONLINE_CHECK_INTERVAL_MS = 10'000;
static constexpr uint32_t PUBLISH_STATUS_INTERVAL_IN_SECONDS = 30;
static constexpr uint8_t ROOM_NUMBER = 1;
static constexpr uint GREEN_LED_GPIO = 18;
static constexpr uint YELLOW_LED_GPIO = 17;
static constexpr uint RED_LED_GPIO = 16;
static constexpr uint32_t GREEN_LED_MASK = 1u << GREEN_LED_GPIO;
static constexpr uint32_t YELLOW_LED_MASK = 1u << YELLOW_LED_GPIO;
static constexpr uint32_t RED_LED_MASK = 1u << RED_LED_GPIO;
static constexpr uint32_t AIR_QUALITY_LED_MASK =
    GREEN_LED_MASK | YELLOW_LED_MASK | RED_LED_MASK;

enum class State
{
    Idle,
    Measure,
    Publish,
    Test1,
    Exit
};

enum class Connection
{
    JoinWifi,
    WaitForWifi,
    SyncTime,
    ResolveBroker,
    ConnectBroker,
    Online
};

static void displayAirQuality(MeasureService &measureService)
{
    AirQualityStatus airQuality{};
    uint32_t activeLed = 0;

    if (measureService.getAirQualityStatus(airQuality))
    {
        switch (airQuality.status)
        {
        case AirQualityCodes::Green:
            activeLed = GREEN_LED_MASK;
            break;
        case AirQualityCodes::Yellow:
            activeLed = YELLOW_LED_MASK;
            break;
        case AirQualityCodes::Red:
            activeLed = RED_LED_MASK;
            break;
        }
    }

    gpio_put_masked(AIR_QUALITY_LED_MASK, activeLed);
}

static uint64_t getSampleUnixMs(MqttService &mqttService, absolute_time_t sampleTime)
{
    const uint64_t nowUnixMs = mqttService.getCurrentTimeMilliseconds();
    const int64_t sampleAgeUs = absolute_time_diff_us(sampleTime, get_absolute_time());

    if (sampleAgeUs < 0)
    {
        return 0;
    }

    const uint64_t sampleAgeMs = static_cast<uint64_t>(sampleAgeUs) / 1'000;
    return nowUnixMs > sampleAgeMs ? nowUnixMs - sampleAgeMs : 0;
}

static void publishAirQualityStatus(MqttService &mqttService, MeasureService &measureService)
{
    AirQualityStatus airQuality{};
    if (!measureService.getAirQualityStatus(airQuality))
    {
        return;
    }

    const uint64_t sampleUnixMs = getSampleUnixMs(mqttService, airQuality.sampleTime);
    if (sampleUnixMs == 0)
    {
        return;
    }

    const char *statusText;
    switch (airQuality.status)
    {
    case AirQualityCodes::Red:
        statusText = "RED";
        break;
    case AirQualityCodes::Yellow:
        statusText = "YELLOW";
        break;
    case AirQualityCodes::Green:
        statusText = "GREEN";
        break;
    default:
        return;
    }

    char topic[40];
    const int topicLength = snprintf(topic, sizeof(topic), "rooms/%u/status", static_cast<unsigned>(ROOM_NUMBER));

    char payload[64];
    const int payloadLength = snprintf(payload, sizeof(payload), "{\"status\": \"%s\", \"timestamp\": %" PRIu64 "}", statusText, sampleUnixMs);

    if (topicLength < 0 || static_cast<size_t>(topicLength) >= sizeof(topic) ||
        payloadLength < 0 || static_cast<size_t>(payloadLength) >= sizeof(payload))
    {
        printf("Could not format MQTT air quality status\n");
        return;
    }

    const err_t result = mqttService.publish(topic, payload, static_cast<uint16_t>(payloadLength), true);
    if (result != ERR_OK)
    {
        printf("Air quality status publish failed (%d)\n", static_cast<int>(result));
    }
}

static void publishMeasurements(MeasureService &measureService, MqttService &mqttService)
{
    FilteredData data{};

    if (!measureService.getLatestAverage(data))
    {
        printf("MQTT publish skipped: no fresh measurement average\n");
        return;
    }

    const uint64_t sampleUnixMs = getSampleUnixMs(mqttService, data.sampleTime);
    if (sampleUnixMs == 0)
    {
        printf("MQTT publish skipped: UTC clock is unavailable\n");
        return;
    }

    char topic[32];
    const int topicLength = snprintf(topic, sizeof(topic), "rooms/%u/readings", static_cast<unsigned>(ROOM_NUMBER));

    char payload[512];
    const int payloadLength = serializeReadingToJson(data.movingAverage, sampleUnixMs, payload, sizeof(payload));

    if (payloadLength < 0 || topicLength < 0 || static_cast<size_t>(topicLength) >= sizeof(topic))
    {
        printf("Could not format MQTT measurement message\n");
        return;
    }

    const err_t publishResult = mqttService.publish(topic, payload, static_cast<uint16_t>(payloadLength));

    if (publishResult != ERR_OK)
    {
        printf("MQTT publish failed (%d)\n", static_cast<int>(publishResult));
    }
}

static absolute_time_t performMeasurement(MeasureService &measureService)
{
    const MeasureResult initResult = measureService.initAM2302();

    if (initResult != MeasureResult::Ok)
    {
        printf("AM2302 initialization failed (%d)\n", static_cast<int>(initResult));
        return at_the_end_of_time;
    }
    switch (measureService.sampleIfDue())
    {
    case MeasureResult::Ok:
    {
        FilteredData average{};
        if (measureService.getLatestAverage(average))
        {
            printf("SMA: %.1f C, %.1f%% humidity\n", average.movingAverage.temperature, average.movingAverage.humidity);
        }
        else
        {
            printf("Sample recorded. Waiting for a full SMA window.\n");
        }
        break;
    }
    case MeasureResult::Timeout:
    {
        printf("AM2302 reading timed out\n");
        break;
    }
    case MeasureResult::BadChecksum:
    {
        printf("AM2302 reading had a bad checksum\n");
        break;
    }
    case MeasureResult::NotDue:
    case MeasureResult::NotInitialized:
        break;
    }

    return measureService.getNextSampleTime();
}

static void publishHeartbeat(MqttService &mqttService)
{

    const uint64_t currentTimeMs = mqttService.getCurrentTimeMilliseconds();

    if (currentTimeMs == 0)
    {
        printf("Heartbeat skipped: UTC clock is unavailable\n");
    }

    char topic[32];
    const int topicLength = snprintf(topic, sizeof(topic), "rooms/%u/heartbeat", ROOM_NUMBER);

    char payload[100];
    const int payloadLength = snprintf(payload, sizeof(payload), "{\"roomId\": \"%u\", \"timestamp\": %" PRIu64 "}", ROOM_NUMBER, currentTimeMs);

    if (topicLength < 0 || static_cast<size_t>(topicLength) >= sizeof(topic) || payloadLength < 0 || static_cast<size_t>(payloadLength) >= sizeof(payload))
    {
        printf("Could not format MQTT heartbeat\n");
        return;
    }

    const err_t publishResult = mqttService.publish(topic, payload, static_cast<uint16_t>(payloadLength));

    if (publishResult != ERR_OK)
    {
        printf("Heartbeat publish failed (%d)\n", static_cast<int>(publishResult));
    }
}

static State nextState(State state)
{
    int key;
    while ((key = getchar_timeout_us(0)) >= 0)
    {
        switch (key)
        {
        case 'i':
            state = State::Idle;
            break;
        case 't':
            state = State::Test1;
            break;
        case 'p':
            state = State::Publish;
            break;
        case 'm':
            state = State::Measure;
            break;
        case 'q':
            return State::Exit;
        default:
            break;
        }
    }
    return state;
}

int main()
{
    stdio_init_all();

    stdio_set_chars_available_callback([](void *)
                                       { __sev(); }, nullptr);

    gpio_init_mask(AIR_QUALITY_LED_MASK);
    gpio_put_masked(AIR_QUALITY_LED_MASK, 0);
    gpio_set_dir_out_masked(AIR_QUALITY_LED_MASK);

    // Initialise the Wi-Fi chip
    if (cyw43_arch_init())
    {
        printf("Wi-Fi init failed\n");
        return -1;
    }

    cyw43_arch_enable_sta_mode();

    printf("Connecting to %s...\n", WIFI_SSID);
    printf("System Clock Frequency is %d Hz\n", clock_get_hz(clk_sys));
    printf("USB Clock Frequency is %d Hz\n", clock_get_hz(clk_usb));

    MqttService &mqttService = MqttService::getInstance();
    Connection connection = Connection::JoinWifi;
    absolute_time_t nextConnectionCheck = get_absolute_time();
    absolute_time_t wifiJoinDeadline = at_the_end_of_time;

    MeasureService &measureService = MeasureService::getInstance();

    printf("Starting the main loop.\n");

    State state = State::Publish;

    const uint32_t publishIntervalMs = PUBLISH_MEASUREMENT_INTERVAL_IN_SECONDS * 1000;
    const uint32_t heartbeatIntervalMs = PUBLISH_HEARTBEAT_INTERVAL_IN_SECONDS * 1000;
    const uint32_t statusIntervalMs = PUBLISH_STATUS_INTERVAL_IN_SECONDS * 1000;

    absolute_time_t nextPublishMeasurementTime = at_the_end_of_time;
    absolute_time_t nextHeartbeatTime = at_the_end_of_time;
    absolute_time_t nextStatusPublishTime = at_the_end_of_time;

    while (true)
    {
        state = nextState(state);
        if (state == State::Exit)
        {
            printf("Program finished\n");
            return 0;
        }

        if (time_reached(nextConnectionCheck))
        {

            cyw43_arch_lwip_begin();
            const int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
            cyw43_arch_lwip_end();

            nextConnectionCheck = make_timeout_time_ms(CONNECTION_POLL_MS);

            if (connection != Connection::JoinWifi && connection != Connection::WaitForWifi && link != CYW43_LINK_UP)
            {
                printf("Wi-Fi lost. Reconnecting.\n");
                mqttService.disconnect();
                nextHeartbeatTime = at_the_end_of_time;
                connection = Connection::JoinWifi;
            }

            switch (connection)
            {
            case Connection::JoinWifi:
            {
                if (link == CYW43_LINK_UP)
                {
                    connection = Connection::SyncTime;
                    break;
                }

                const int error = cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);

                if (error == 0)
                {
                    wifiJoinDeadline = make_timeout_time_ms(WIFI_JOIN_TIMEOUT_MS);
                    connection = Connection::WaitForWifi;
                }
                else
                {
                    printf("Could not start Wi-Fi join (%d). Retrying.\n", error);
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                break;
            }

            case Connection::WaitForWifi:
                if (link == CYW43_LINK_UP)
                {
                    printf("Wi-Fi connected\n");
                    connection = Connection::SyncTime;
                }
                else if (link == CYW43_LINK_BADAUTH || link == CYW43_LINK_FAIL || time_reached(wifiJoinDeadline))
                {
                    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
                    printf("Wi-Fi join failed (link status %d). Retrying.\n", link);
                    connection = Connection::JoinWifi;
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                break;

            case Connection::SyncTime:
            {
                const err_t error = mqttService.startSntp();
                if (error == ERR_OK)
                {
                    connection = Connection::ResolveBroker;
                }
                else if (error != ERR_INPROGRESS)
                {
                    printf("Could not start SNTP (%d). Retrying.\n", static_cast<int>(error));
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                // While SNTP is in progress, lwIP retries unanswered requests.
                break;
            }

            case Connection::ResolveBroker:
            {
                const err_t error = mqttService.resolveBrokerAddress();
                if (error == ERR_OK)
                {
                    connection = Connection::ConnectBroker;
                }
                else if (error != ERR_INPROGRESS)
                {
                    printf("Broker DNS failed (%d). Retrying.\n", static_cast<int>(error));
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                break;
            }

            case Connection::ConnectBroker:
            {
                err_t error = mqttService.startService();
                if (error == ERR_OK)
                {
                    error = Benchmark::subscribe(ROOM_NUMBER);
                }

                if (error == ERR_OK)
                {
                    printf("MQTT connected and listening for benchmark commands\n");
                    connection = Connection::Online;
                    nextHeartbeatTime = get_absolute_time();
                }
                else
                {
                    printf("MQTT connection or subscription failed (%d). Retrying.\n", static_cast<int>(error));
                    mqttService.disconnect();
                    connection = Connection::ResolveBroker;
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                break;
            }

            case Connection::Online:
                if (mqttService.isConnected())
                {
                    nextConnectionCheck = make_timeout_time_ms(ONLINE_CHECK_INTERVAL_MS);
                }
                else
                {
                    printf("MQTT disconnected. Reconnecting.\n");
                    mqttService.disconnect();
                    nextHeartbeatTime = at_the_end_of_time;
                    connection = Connection::ResolveBroker;
                    nextConnectionCheck = make_timeout_time_ms(CONNECTION_RETRY_MS);
                }
                break;
            }
        }

        const bool mqttReady = connection == Connection::Online;

        if (mqttReady)
        {
            Benchmark::acceptPendingCommand();
        }

        absolute_time_t earlierWake = at_the_end_of_time;

        const bool runningBenchmark = Benchmark::isRunning();
        switch (runningBenchmark ? State::Test1 : state)
        {
        case State::Idle:
        {
            break;
        }
        case State::Test1:
        {
            earlierWake = Benchmark::update();
            if (runningBenchmark && !Benchmark::isRunning())
            {
                earlierWake = get_absolute_time();
            }
            break;
        }

        case State::Publish:
        {
            earlierWake = performMeasurement(measureService);

            if (!mqttReady)
            {
                break;
            }

            if (is_at_the_end_of_time(nextPublishMeasurementTime))
            {
                const absolute_time_t now = get_absolute_time();
                nextPublishMeasurementTime = delayed_by_ms(now, publishIntervalMs);
                nextStatusPublishTime = delayed_by_ms(now, statusIntervalMs);
            }

            if (time_reached(nextPublishMeasurementTime))
            {
                publishMeasurements(measureService, mqttService);
                nextPublishMeasurementTime = getNextDeadline(nextPublishMeasurementTime, get_absolute_time(), publishIntervalMs);
            }

            if (time_reached(nextStatusPublishTime))
            {
                publishAirQualityStatus(mqttService, measureService);
                nextStatusPublishTime = getNextDeadline(nextStatusPublishTime, get_absolute_time(), statusIntervalMs);
            }

            earlierWake = absolute_time_min(earlierWake, nextPublishMeasurementTime);
            earlierWake = absolute_time_min(earlierWake, nextStatusPublishTime);
            break;
        }
        case State::Measure:
        {
            earlierWake = performMeasurement(measureService);
            break;
        }
        default:
        {
            break;
        }
        }

        displayAirQuality(measureService);

        if (time_reached(nextHeartbeatTime))
        {
            publishHeartbeat(mqttService);
            nextHeartbeatTime = getNextDeadline(nextHeartbeatTime, get_absolute_time(), heartbeatIntervalMs);
        }

        earlierWake = absolute_time_min(earlierWake, nextHeartbeatTime);

        if (state != State::Publish)
        {
            nextPublishMeasurementTime = at_the_end_of_time;
            nextStatusPublishTime = at_the_end_of_time;
        }


        earlierWake = absolute_time_min(earlierWake, nextConnectionCheck);
        // MQTT and serial callbacks signal an event when the main loop has work.
        best_effort_wfe_or_timeout(earlierWake);
    }
}
