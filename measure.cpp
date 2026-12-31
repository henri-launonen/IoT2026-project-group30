#include "measure.h"
#include "utils.h"

MeasureService& MeasureService::getInstance() {
    static MeasureService instance;
    return instance;
}


MeasureResult MeasureService::initAM2302() {

    if (dhtHandle.pio != nullptr) {
        return MeasureResult::Ok;
    }

    dht_init(&dhtHandle, DHT22, pio0, AM2302_PIN, false);

    sleep_ms(2000);

    pio_sm_clear_fifos(dhtHandle.pio, dhtHandle.sm);
    dht_start_measurement(&dhtHandle);

    const dht_result_t status = dht_finish_measurement_blocking(&dhtHandle, nullptr, nullptr);
    nextSampleTime = delayed_by_ms(get_absolute_time(), AM2302_COOLDOWN_IN_MS);
    
    if (status == DHT_RESULT_OK) {
        return MeasureResult::Ok;
    }

    nextSampleTime = at_the_end_of_time;
    dht_deinit(&dhtHandle);
    return status == DHT_RESULT_TIMEOUT ? MeasureResult::Timeout : MeasureResult::BadChecksum;

}


MeasureResult MeasureService::sampleIfDue() {

    if (nextSampleTime == at_the_end_of_time) {
        return MeasureResult::NotInitialized;
    }

    if (!time_reached(nextSampleTime)) {
        return MeasureResult::NotDue;
    }

    AM2302Data sample{};
    
    pio_sm_clear_fifos(dhtHandle.pio, dhtHandle.sm);
    dht_start_measurement(&dhtHandle);

    const dht_result_t result = dht_finish_measurement_blocking(&dhtHandle, &sample.humidity, &sample.temperature);

    const absolute_time_t sampleTime = get_absolute_time();
    const absolute_time_t cooldownEndTime = delayed_by_ms(sampleTime, AM2302_COOLDOWN_IN_MS);

    nextSampleTime = getNextDeadline(nextSampleTime, cooldownEndTime, SAMPLE_INTERVAL_IN_MS);

    if (result == DHT_RESULT_TIMEOUT) {
        return MeasureResult::Timeout;
    }

    if (result == DHT_RESULT_BAD_CHECKSUM) {
        return MeasureResult::BadChecksum;
    }

    addSample(sample, sampleTime);
    return MeasureResult::Ok;

}

void MeasureService::addSample(const AM2302Data &sample, absolute_time_t sampleTime) {

    if (sampleCount > 0 && absolute_time_diff_us(lastSampleTime, sampleTime) > MAX_SAMPLE_GAP_IN_US) {
        nextIndex = 0;
        sampleCount = 0;
        temperatureSum = 0.0f;
        humiditySum = 0.0f;
    }


    AM2302Data &dataPoint = samples[nextIndex];
    if (sampleCount == SMA_WINDOW_SIZE) {
        temperatureSum -= dataPoint.temperature;
        humiditySum -= dataPoint.humidity;
    }
    else {
        sampleCount++;
    }

    dataPoint = sample;
    temperatureSum += sample.temperature;
    humiditySum += sample.humidity;
    nextIndex = (nextIndex + 1) % SMA_WINDOW_SIZE;
    lastSampleTime = sampleTime;

}


bool MeasureService::getLatestAverage(FilteredData &result) {

    if (sampleCount < SMA_WINDOW_SIZE || absolute_time_diff_us(lastSampleTime, get_absolute_time()) > MAX_SAMPLE_GAP_IN_US) {
        return false;
    }

    result.movingAverage.temperature = temperatureSum / SMA_WINDOW_SIZE;
    result.movingAverage.humidity = humiditySum / SMA_WINDOW_SIZE;
    result.sampleTime = lastSampleTime;



    return true;
}

bool MeasureService::getAirQualityStatus(AirQualityStatus& result) {

    FilteredData data{};

    bool avgResult = getLatestAverage(data);

    if (!avgResult) {
        return avgResult;
    }

    result.sampleTime = data.sampleTime;
    if (data.movingAverage.temperature >= 28 || data.movingAverage.humidity >= 70.0f) {
        result.status = AirQualityCodes::Red;
    }
    else if (data.movingAverage.temperature >= 24 || data.movingAverage.humidity >= 55.0f) {
        result.status = AirQualityCodes::Yellow;
    }
    else {
        result.status = AirQualityCodes::Green;
    }

    return true;

}

