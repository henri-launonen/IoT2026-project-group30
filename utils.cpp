#include "utils.h"



absolute_time_t getNextDeadline(absolute_time_t desiredDeadline, absolute_time_t deadlineLowerBound, uint32_t sampleIntervalMs)
{

    const uint64_t sampleIntervalUs = static_cast<uint64_t>(sampleIntervalMs) * 1000;

    const int64_t timePastDeadlineUs = absolute_time_diff_us(desiredDeadline, deadlineLowerBound);

    if(timePastDeadlineUs < 0 ) {
        return desiredDeadline;
    }

    const uint64_t intervalsToAdvance = (static_cast<uint64_t>(timePastDeadlineUs) / sampleIntervalUs) + 1;

    return delayed_by_us(desiredDeadline, intervalsToAdvance * sampleIntervalUs);

}

int serializeReadingToJson(const AM2302Data &data, uint64_t timestampUnixMilliseconds, char *buffer, size_t bufferSize)
{
    if (buffer == nullptr || bufferSize == 0 || timestampUnixMilliseconds == 0)
    {
        return -1;
    }

    const int length = snprintf(
        buffer, bufferSize,
        "{\"temperature\": %.1f, \"humidity\": %.1f, "
        "\"co2\": null, \"co\": null, \"pm25\": null, \"pm10\": null, "
        "\"timestamp\": %" PRIu64 "}",
        data.temperature, data.humidity, timestampUnixMilliseconds);

    if (length < 0 || static_cast<size_t>(length) >= bufferSize)
    {
        return -1;
    }

    return length;
}