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
#include <dht.h>
#include <inttypes.h>
#include <math.h>

static constexpr uint AM2302_PIN = 28;
static constexpr uint32_t SAMPLE_INTERVAL_IN_MS = 3000;
static constexpr uint8_t SMA_WINDOW_SIZE = 6;
static constexpr uint32_t AM2302_COOLDOWN_IN_MS = 2000;
constexpr int64_t MAX_SAMPLE_GAP_IN_US = 10000000;

enum class MeasureResult
{
    Ok,
    NotInitialized,
    Timeout,
    BadChecksum,
    NotDue
};

enum class AirQualityCodes {
    Green,
    Yellow,
    Red
};

typedef struct {
    AirQualityCodes status;
    absolute_time_t sampleTime;
} AirQualityStatus;


typedef struct
{
    float temperature;
    float humidity;
} AM2302Data;

typedef struct
{
    AM2302Data movingAverage;
    absolute_time_t sampleTime;
} FilteredData;

class MeasureService
{

public:
    static MeasureService &getInstance();
    MeasureResult initAM2302();
    MeasureResult sampleIfDue();
    bool getLatestAverage(FilteredData &result);
    bool getAirQualityStatus(AirQualityStatus& result);
    absolute_time_t getNextSampleTime() const
    {
        return nextSampleTime;
    }

    MeasureService(const MeasureService &) = delete;
    MeasureService &operator=(const MeasureService &) = delete;
    MeasureService(MeasureService &&) = delete;
    MeasureService &operator=(MeasureService &&) = delete;

private:
    AM2302Data samples[SMA_WINDOW_SIZE]{};
    uint8_t sampleCount = 0;
    uint8_t nextIndex = 0;
    float temperatureSum = 0.0f;
    float humiditySum = 0.0f;
    dht_t dhtHandle{};
    absolute_time_t nextSampleTime = at_the_end_of_time;
    absolute_time_t lastSampleTime = at_the_end_of_time;
    MeasureService() = default;
    ~MeasureService() = default;

    void addSample(const AM2302Data &sample, absolute_time_t sampleTime);
};