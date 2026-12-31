package com.iot2026.app.ui.benchmark

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.iot2026.app.data.benchmark.BenchmarkPublisher
import com.iot2026.app.data.benchmark.BenchmarkTracker
import com.iot2026.app.data.model.BenchmarkCommand
import com.iot2026.app.data.mqtt.MqttManager
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/**
 * Controller for benchmark screens. Mostly AI-coded.
 * Coordinates MQTT, timing and benchmark state. BenchmarkTracker calculates metrics.
 */
class BenchmarkScreenViewModel(
    private val benchmarkPublisher: BenchmarkPublisher,
    private val mqtt: MqttManager
) : ViewModel() {
    private val tracker = BenchmarkTracker()
    val results = tracker.results
    // Phase of the benchmark.
    private val _phase = MutableStateFlow("idle")
    val phase = _phase.asStateFlow()
    private var job: Job? = null

    private companion object {
        const val FIRST_MESSAGE_TIMEOUT_MS = 5_000L
        const val RESULT_TIMEOUT_MS = 30_000L
    }

    // Collect benchmark messages and pass each message to BenchmarkTracker, which updates the results
    init {
        viewModelScope.launch {
            mqtt.benchmarkMessages.collect { (topic, payload, receivedAt) ->
                tracker.accept(topic, payload, receivedAt)
            }
        }
    }

    fun startBenchmark(command: BenchmarkCommand, rooms: Set<String>) {
        // Reject an empty selection or a concurrent benchmark
        if (rooms.isEmpty() || job?.isActive == true) return
        job = viewModelScope.launch {
            // EMQX Cloud Serverless allows only 10 subscriptions per client.
            // Use two wildcards instead of two subscriptions per room. The tracker
            // filters messages to the selected rooms and the current run ID.
            val topics = listOf(
                "rooms/+/benchmark/data",
                "rooms/+/benchmark/result"
            )
            _phase.value = "starting"
            // Initialize the tracker with the run ID, selected rooms, benchmark duration and publishing interval.
            tracker.begin(command.runId, rooms, command.durationMs, command.intervalMs)
            try {
                // Subscribe to the benchmark topics.
                // NOTE: can subscribe fail to register before the benchmark clients publish?
                // Should subscribes be synchronous with ack callback?
                for (topic in topics) mqtt.subscribe(topic)
                // Publish the benchmark commands for all participating rooms.
                benchmarkPublisher.publish(command, rooms)
                // Wait at most 5 seconds for the first benchmark message, else timeout.
                val windowStart = withTimeoutOrNull(FIRST_MESSAGE_TIMEOUT_MS) {
                    tracker.windowStart.first { it != null }
                } ?: error("No benchmark data received")
                // The benchmark window starts after the first valid data message and lasts command.durationMs
                _phase.value = "running"
                val elapsedMs = System.currentTimeMillis() - windowStart
                delay(maxOf(0L, command.durationMs.toLong() - elapsedMs))
                // Waits up to 30 seconds for the remaining messages and results to arrive
                // (not counted as received).
                _phase.value = "finishing"
                val completed = withTimeoutOrNull(RESULT_TIMEOUT_MS) {
                    tracker.completion.first { it }
                }
                if (completed != true) error("Timed out waiting for benchmark messages")
                _phase.value = "finished"
            } catch (e: kotlinx.coroutines.CancellationException) {
                _phase.value = "idle"
                throw e
            } catch (e: Exception) {
                _phase.value = "error"
            } finally {
                // Subscription cleanup
                tracker.end()
                topics.forEach { runCatching { mqtt.unsubscribe(it) } }
            }
        }
    }

    fun reset() {
        job?.cancel()
        _phase.value = "idle"
    }
}