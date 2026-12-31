#pragma once

#include "lwip/err.h"
#include "pico/time.h"

namespace Benchmark
{
    err_t subscribe(uint8_t roomNumber);
    void acceptPendingCommand();
    bool isRunning();
    absolute_time_t update();
}
