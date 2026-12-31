#pragma once
#include "pico/time.h"
#include <math.h>
#include "measure.h"

absolute_time_t getNextDeadline(absolute_time_t desiredDeadline, absolute_time_t deadlineLowerBound, uint32_t sampleIntervalMs);
int serializeReadingToJson(const AM2302Data &data, uint64_t timestampUnixMilliseconds, char *buffer, size_t bufferSize);