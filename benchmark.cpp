#include "benchmark.h"
#include "mqtt.h"
#include "utils.h"
#include "pico/critical_section.h"

#include <charconv>
#include <cinttypes>
#include <cstring>
#include <optional>
#include <string_view>

namespace
{
constexpr size_t MAX_COMMAND_BYTES = 256;
constexpr uint16_t MAX_PAYLOAD_BYTES = 512;
constexpr uint32_t ACK_WAIT_MS = 10'000;
constexpr uint32_t RESULT_RETRY_MS = 2'000;

struct Command
{
    // Keep the validated JSON string, including quotes and escapes, for the reply.
    char runId[128]{};
    uint32_t durationMs = 0;
    uint32_t intervalMs = 0;
    uint32_t payloadBytes = 0;
};

struct Run
{
    Command command{};
    absolute_time_t start{};
    absolute_time_t end{};
    absolute_time_t nextPublish{};
    absolute_time_t ackDeadline{};
    absolute_time_t resultDeadline{};
    uint32_t queued = 0;
    std::optional<uint32_t> sentCount;
    bool active = false;
};

struct Acknowledgements
{
    uintptr_t generation = 0;
    uint32_t completed = 0;
    uint32_t successful = 0;
};

Run run;
// The main loop and lwIP callbacks share the command mailbox and ACK counters.
critical_section_t benchmarkLock;
Acknowledgements acknowledgements;
char commandTopic[40];
char dataTopic[40];
char resultTopic[40];
char incoming[MAX_COMMAND_BYTES];
size_t expectedBytes = 0;
size_t receivedBytes = 0;
char pending[MAX_COMMAND_BYTES];
size_t pendingBytes = 0;

void skipWhitespace(std::string_view &json)
{
    const size_t first = json.find_first_not_of(" \t\r\n");
    json.remove_prefix(first == std::string_view::npos ? json.size() : first);
}

bool take(std::string_view &json, char delimiter)
{
    skipWhitespace(json);
    if (json.empty() || json.front() != delimiter)
    {
        return false;
    }
    json.remove_prefix(1);
    return true;
}

std::string_view takeString(std::string_view &json)
{
    if (!take(json, '"'))
    {
        return {};
    }
    for (size_t i = 0; i < json.size(); ++i)
    {
        const char ch = json[i];
        if (ch == '"')
        {
            const std::string_view token(json.data() - 1, i + 2);
            json.remove_prefix(i + 1);
            return token;
        }
        if (static_cast<unsigned char>(ch) < 0x20)
        {
            return {};
        }
        if (ch == '\\')
        {
            if (++i == json.size())
            {
                return {};
            }
            if (json[i] == 'u')
            {
                constexpr std::string_view hex = "0123456789abcdefABCDEF";
                if (json.size() - i < 5 ||
                    json.substr(i + 1, 4).find_first_not_of(hex) != std::string_view::npos)
                {
                    return {};
                }
                i += 4;
            }
            else if (std::string_view("\"\\/bfnrt").find(json[i]) == std::string_view::npos)
            {
                return {};
            }
        }
    }
    return {};
}

bool takePositiveInteger(std::string_view &json, uint32_t &value)
{
    skipWhitespace(json);
    if (json.empty() || json.front() < '1' || json.front() > '9')
    {
        return false;
    }
    const auto result = std::from_chars(json.data(), json.data() + json.size(), value);
    if (result.ec != std::errc{})
    {
        return false;
    }
    json.remove_prefix(static_cast<size_t>(result.ptr - json.data()));
    return true;
}

bool parseCommand(std::string_view json, Command &command)
{
    if (!take(json, '{'))
    {
        return false;
    }
    for (unsigned field = 0; field < 4; ++field)
    {
        if (field != 0 && !take(json, ','))
        {
            return false;
        }
        const std::string_view key = takeString(json);
        if (!take(json, ':'))
        {
            return false;
        }
        if (key == "\"runId\"" && command.runId[0] == '\0')
        {
            const std::string_view id = takeString(json);
            if (id.size() <= 2 || id.size() >= sizeof(command.runId))
            {
                return false;
            }
            std::memcpy(command.runId, id.data(), id.size());
            continue;
        }

        uint32_t *value = nullptr;
        if (key == "\"durationMs\"")
        {
            value = &command.durationMs;
        }
        else if (key == "\"intervalMs\"")
        {
            value = &command.intervalMs;
        }
        else if (key == "\"payloadBytes\"")
        {
            value = &command.payloadBytes;
        }
        if (value == nullptr || *value != 0 || !takePositiveInteger(json, *value))
        {
            return false;
        }
    }
    if (!take(json, '}'))
    {
        return false;
    }
    skipWhitespace(json);
    return json.empty() && command.payloadBytes <= MAX_PAYLOAD_BYTES;
}

bool formatData(const Command &command, uint32_t sequence, uint64_t sentAt,
                char (&payload)[MAX_PAYLOAD_BYTES + 1])
{
    const int prefix = snprintf(payload, sizeof(payload),
                                "{\"runId\":%s,\"sequence\":%" PRIu32 ",\"sentAt\":%" PRIu64 ",\"payload\":\"",
                                command.runId, sequence, sentAt);
    if (prefix < 0 || static_cast<size_t>(prefix) + 2 > command.payloadBytes)
    {
        return false;
    }
    std::memset(payload + prefix, 'x', command.payloadBytes - prefix - 2);
    payload[command.payloadBytes - 2] = '"';
    payload[command.payloadBytes - 1] = '}';
    payload[command.payloadBytes] = '\0';
    return true;
}

void onIncomingPublish(void *, const char *topic, u32_t length)
{
    receivedBytes = 0;
    expectedBytes = length <= sizeof(incoming) && std::strcmp(topic, commandTopic) == 0 ? length : 0;
}

void onIncomingData(void *, const u8_t *data, u16_t length, u8_t flags)
{
    if (expectedBytes == 0 || length > expectedBytes - receivedBytes)
    {
        expectedBytes = 0;
        return;
    }
    if (length != 0)
    {
        std::memcpy(incoming + receivedBytes, data, length);
        receivedBytes += length;
    }
    if (flags & MQTT_DATA_FLAG_LAST)
    {
        if (receivedBytes == expectedBytes)
        {
            critical_section_enter_blocking(&benchmarkLock);
            std::memcpy(pending, incoming, receivedBytes);
            pendingBytes = receivedBytes;
            critical_section_exit(&benchmarkLock);
            __sev();
        }
        expectedBytes = 0;
    }
}

void onDataAcknowledged(void *context, err_t result)
{
    // The generation travels with each request so late ACKs cannot count for
    // a replacement run, even if both use the same MQTT connection.
    critical_section_enter_blocking(&benchmarkLock);
    const bool currentRun = reinterpret_cast<uintptr_t>(context) == acknowledgements.generation;
    if (currentRun)
    {
        ++acknowledgements.completed;
        if (result == ERR_OK)
        {
            ++acknowledgements.successful;
        }
    }
    critical_section_exit(&benchmarkLock);
    if (currentRun)
    {
        __sev();
    }
}
}

err_t Benchmark::subscribe(uint8_t roomNumber)
{
    static bool initialized = false;
    if (!initialized)
    {
        critical_section_init(&benchmarkLock);

        const unsigned room = roomNumber;
        snprintf(commandTopic, sizeof(commandTopic), "rooms/%u/benchmark/command", room);
        snprintf(dataTopic, sizeof(dataTopic), "rooms/%u/benchmark/data", room);
        snprintf(resultTopic, sizeof(resultTopic), "rooms/%u/benchmark/result", room);

        initialized = true;
    }

    return MqttService::getInstance().subscribe(
        commandTopic, onIncomingPublish, onIncomingData, nullptr);
}
void Benchmark::acceptPendingCommand()
{
    char json[MAX_COMMAND_BYTES];
    critical_section_enter_blocking(&benchmarkLock);
    const size_t length = pendingBytes;
    if (length != 0)
    {
        std::memcpy(json, pending, length);
        pendingBytes = 0;
    }
    critical_section_exit(&benchmarkLock);
    if (length == 0)
    {
        return;
    }

    Command command;
    if (!parseCommand(std::string_view(json, length), command))
    {
        puts("Invalid benchmark command");
        return;
    }
    if (std::strcmp(command.runId, run.command.runId) == 0)
    {
        return;
    }

    const uint64_t nowMs = MqttService::getInstance().getCurrentTimeMilliseconds();
    const uint32_t lastSequence = (command.durationMs - 1) / command.intervalMs;
    char payload[MAX_PAYLOAD_BYTES + 1];
    if (nowMs == 0 || !formatData(command, lastSequence, nowMs + command.durationMs, payload))
    {
        puts("Benchmark requires a synchronized clock and a payload that fits its metadata");
        return;
    }

    printf("Benchmark %s starting: %" PRIu32 " ms duration, %" PRIu32 " ms interval, %" PRIu32 " bytes\n",
           command.runId, command.durationMs, command.intervalMs, command.payloadBytes);
    critical_section_enter_blocking(&benchmarkLock);
    acknowledgements = {acknowledgements.generation + 1, 0, 0};
    critical_section_exit(&benchmarkLock);

    run = {};
    run.command = command;
    run.start = get_absolute_time();
    run.end = delayed_by_ms(run.start, command.durationMs);
    run.nextPublish = run.start;
    run.ackDeadline = delayed_by_ms(run.end, ACK_WAIT_MS);
    run.active = true;
}

bool Benchmark::isRunning()
{
    return run.active;
}

absolute_time_t Benchmark::update()
{
    if (!run.active)
    {
        return at_the_end_of_time;
    }

    MqttService &mqtt = MqttService::getInstance();
    const absolute_time_t now = get_absolute_time();
    if (absolute_time_diff_us(now, run.end) > 0)
    {
        if (absolute_time_diff_us(run.nextPublish, now) >= 0)
        {
            const uint64_t elapsedUs = absolute_time_diff_us(run.start, now);
            const uint64_t intervalUs = static_cast<uint64_t>(run.command.intervalMs) * 1'000;
            const uint32_t sequence = static_cast<uint32_t>(elapsedUs / intervalUs);
            const absolute_time_t nextSlot = getNextDeadline(run.nextPublish, now, run.command.intervalMs);
            char payload[MAX_PAYLOAD_BYTES + 1];
            const uint64_t sentAt = mqtt.getCurrentTimeMilliseconds();
            if (formatData(run.command, sequence, sentAt, payload) && !time_reached(run.end))
            {
                const err_t result = mqtt.publish(dataTopic, payload, static_cast<uint16_t>(run.command.payloadBytes),
                                                 false, onDataAcknowledged,
                                                 reinterpret_cast<void *>(acknowledgements.generation));
                if (result == ERR_OK)
                {
                    ++run.queued;
                }
                else if (result == ERR_MEM)
                {
                    // Retry while this slot is current if lwIP's send queue fills.
                    return absolute_time_min(absolute_time_min(make_timeout_time_ms(5), nextSlot), run.end);
                }
            }
            run.nextPublish = nextSlot;
        }
        return absolute_time_min(run.nextPublish, run.end);
    }

    if (!run.sentCount)
    {
        critical_section_enter_blocking(&benchmarkLock);
        const Acknowledgements counts = acknowledgements;
        critical_section_exit(&benchmarkLock);
        if (counts.completed < run.queued && !time_reached(run.ackDeadline))
        {
            return run.ackDeadline;
        }
        run.sentCount = counts.successful;
        run.resultDeadline = delayed_by_ms(now, RESULT_RETRY_MS);
    }

    char resultPayload[sizeof(run.command.runId) + 40];
    const int length = snprintf(resultPayload, sizeof(resultPayload), "{\"runId\":%s,\"sentCount\":%" PRIu32 "}",
                                run.command.runId, *run.sentCount);
    const err_t result = mqtt.publish(resultTopic, resultPayload, static_cast<uint16_t>(length), false);
    if (result == ERR_MEM && !time_reached(run.resultDeadline))
    {
        return absolute_time_min(make_timeout_time_ms(20), run.resultDeadline);
    }
    if (result == ERR_OK)
    {
        printf("Benchmark %s: %" PRIu32 "/%" PRIu32 " queued data messages acknowledged\n",
               run.command.runId, *run.sentCount, run.queued);
    }
    else
    {
        printf("Benchmark result publish failed (%d)\n", static_cast<int>(result));
    }
    run.active = false;
    return at_the_end_of_time;
}

