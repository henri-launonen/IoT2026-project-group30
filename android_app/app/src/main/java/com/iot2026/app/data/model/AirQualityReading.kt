package com.iot2026.app.data.model

/**
 * Data class for air quality status reading
 */
data class AirQualityReading(val roomId: String,         // Same as MQTT topic
                            val airQualityStatus: AirQualityStatus, //RED YELLOW GREEN
                            val timestamp: Long)