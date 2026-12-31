package com.iot2026.app.data.model

/**
 * Sensor reading data class
 */
data class SensorReading(val roomId: String,            // Same as MQTT topic
                         val sensorType: SensorType,
                         val sensorValue: Float?,
                         val timestamp: Long
)