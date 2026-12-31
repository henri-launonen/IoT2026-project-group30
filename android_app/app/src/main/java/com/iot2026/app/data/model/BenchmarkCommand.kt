package com.iot2026.app.data.model

import org.json.JSONObject
import java.util.UUID

/**
 * Data class for forming a benchmark command and forming a JSON from it
 */
data class BenchmarkCommand(
    val runId: String = UUID.randomUUID().toString(),
    val durationMs: Int,
    val intervalMs: Int,
    val payloadBytes: Int,
) {
    init {
        require(durationMs > 0) { "durationMs must be positive" }
        require(intervalMs > 0) { "intervalMs must be positive" }
        require(payloadBytes > 0) { "payloadBytes must be positive" }
    }

    fun toJsonString(): String = JSONObject()
        .put("runId", runId)
        .put("durationMs", durationMs)
        .put("intervalMs", intervalMs)
        .put("payloadBytes", payloadBytes)
        .toString()
}