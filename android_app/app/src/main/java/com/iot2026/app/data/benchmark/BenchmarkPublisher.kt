package com.iot2026.app.data.benchmark

import android.util.Log
import com.iot2026.app.data.model.BenchmarkCommand
import com.iot2026.app.data.mqtt.MqttManager

/**
 * This class is a helper for publishing a benchmark request for evaluation purposes
 */
class BenchmarkPublisher (
    private val mqttManager: MqttManager
) {
    fun publish(command: BenchmarkCommand, roomIds: Set<String>) {
        val json = command.toJsonString()
        roomIds.forEach { roomId ->
            val topic = "rooms/$roomId/benchmark/command"
            try {
                mqttManager.publish(topic = topic, message = json)
                Log.d("BenchmarkPublisher", "Published command for room $roomId")
            } catch (e: Exception) {
                Log.e("BenchmarkPublisher", "Failed to publish command for room $roomId", e)
                throw e
            }
        }
    }
}