package com.iot2026.app.data.benchmark

import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONObject

data class BenchmarkResult(
    val roomId: String,
    val received: Int = 0,
    val sent: Int? = null,
    val meanLatencyMs: Double? = null,
    val throughput: Double = 0.0
) {
    val deliveryPercent: Double?
        get() = sent?.takeIf { it > 0 }?.let { received * 100.0 / it }
}

/**
 * This class handles the benchmark math.
 * Developed mostly with AI.
 */
class BenchmarkTracker {
    private val _results = MutableStateFlow<List<BenchmarkResult>>(emptyList())
    val results = _results.asStateFlow()
    private val _windowStart = MutableStateFlow<Long?>(null)
    val windowStart = _windowStart.asStateFlow()
    private val _completion = MutableStateFlow(false)
    val completion = _completion.asStateFlow()
    private var runId = ""
    private var durationMs = 1
    private var expectedMessageCount = 1
    private var windowEndMs: Long? = null
    private var rooms = emptySet<String>()
    private val sequences = mutableMapOf<String, MutableSet<Int>>()
    // Only messages inside the metrics window contribute to any statistics.
    private val windowSequences = mutableMapOf<String, MutableSet<Int>>()
    private val latencySums = mutableMapOf<String, Long>()
    private val latencyCounts = mutableMapOf<String, Int>()

    // Stores the run ID, selected rooms, test duration and publish interval.
    @Synchronized
    fun begin(id: String, rooms: Set<String>, duration: Int, interval: Int) {
        require(duration > 0) { "duration must be positive" }
        require(interval > 0) { "interval must be positive" }
        this.rooms = rooms
        runId = id
        durationMs = duration
        expectedMessageCount = ((duration.toLong() + interval - 1) / interval).toInt()
        windowEndMs = null
        _windowStart.value = null
        _completion.value = false
        sequences.clear()
        windowSequences.clear()
        latencySums.clear()
        latencyCounts.clear()
        _results.value = rooms.sorted().map { BenchmarkResult(it) }
    }

    // Ignores messages that have wrong run ID, belong to an unselected room or have invalid sequence
    @Synchronized
    fun accept(topic: String, payload: String, receivedAt: Long) {
        val parts = topic.split("/")
        if (parts.size != 4 || parts[0] != "rooms" || parts[2] != "benchmark") return
        val room = parts[1]
        val previous = _results.value.find { it.roomId == room }
        if (previous == null) {
            Log.d("BenchmarkTracker", "No result entry for room $room on $topic")
            return
        }
        val json = try { JSONObject(payload) } catch (_: Exception) { return }
        if (json.optString("runId") != runId) {
            Log.d(
                "BenchmarkTracker",
                "Run ID mismatch on $topic: ${json.optString("runId")} != $runId"
            )
            return
        }
        val updated = when (parts[3]) {
            "data" -> {
                val sequence = json.optInt("sequence", -1)
                if (sequence < 0) return
                val roomSequences = sequences.getOrPut(room) { mutableSetOf() }
                if (!roomSequences.add(sequence)) return

                val start = _windowStart.value ?: receivedAt.also {
                    // The first valid data message from any participant starts
                    // one common metrics window for the entire benchmark run.
                    _windowStart.value = it
                    windowEndMs = it + durationMs.toLong()
                }
                val end = windowEndMs ?: return
                // Count only messages recvd inside the window for the metrics
                // Late messages are retained for completion tracking
                val inWindow = receivedAt >= start && receivedAt < end
                if (!inWindow) {
                    Log.d(
                        "BenchmarkTracker",
                        "Outside window for $topic: receivedAt=$receivedAt start=$start end=$end"
                    )
                }
                if (inWindow) {
                    windowSequences.getOrPut(room) { mutableSetOf() }.add(sequence)
                    val sentAt = json.optLong("sentAt", 0)
                    val latency = receivedAt - sentAt
                    if (sentAt > 0 && latency >= 0) {
                        latencySums[room] = (latencySums[room] ?: 0L) + latency
                        latencyCounts[room] = (latencyCounts[room] ?: 0) + 1
                    }
                }

                val windowCount = windowSequences[room]?.size ?: 0
                previous.copy(
                    // Late messages must not affect benchmark statistics.
                    received = windowCount,
                    meanLatencyMs = latencyCounts[room]?.let {
                        latencySums.getValue(room).toDouble() / it
                    },
                    throughput = windowCount * 1000.0 / durationMs
                )
            }
            "result" -> {
                val sent = json.optInt("sentCount", -1)
                if (sent < 0) return
                previous.copy(sent = sent)
            }
            else -> return
        }
        _results.value = _results.value.map { if (it.roomId == room) updated else it }
        updateCompletion()
        Log.d("BenchmarkTracker", "Accepted $topic; completed=${_completion.value}")
    }

    private fun updateCompletion() {
        val complete = rooms.isNotEmpty() && rooms.all { room ->
            val result = _results.value.find { it.roomId == room }
            val received = sequences[room]?.size ?: 0
            result?.sent != null && received >= expectedMessageCount
        }
        _completion.value = complete
    }

    @Synchronized
    fun end() {
        runId = ""
        windowEndMs = null
        _windowStart.value = null
        _completion.value = false
    }
}
