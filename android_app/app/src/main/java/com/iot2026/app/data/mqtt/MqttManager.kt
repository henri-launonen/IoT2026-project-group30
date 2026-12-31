package com.iot2026.app.data.mqtt

import android.util.Log
import com.iot2026.app.data.model.SensorReading
import com.iot2026.app.data.model.AirQualityReading
import com.iot2026.app.data.model.AirQualityStatus
import com.iot2026.app.data.model.SensorType
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import org.eclipse.paho.client.mqttv3.*
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence
import org.json.JSONObject
import java.util.UUID
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlinx.coroutines.suspendCancellableCoroutine

/**
 * Class for handling low-level MQTT operations.
 */
class MqttManager() {
    private val brokerUrl = "ssl://sf1d96ba.ala.eu-central-1.emqxsl.com:8883"
    private val clientId = "android_client_${UUID.randomUUID()}"

    private val client = MqttAsyncClient(
        brokerUrl,
        clientId,
        MemoryPersistence()
    )
    // Private mutable streams for this manager. Push data into this to make available to ViewModels
    private val _readings = MutableSharedFlow<SensorReading>(
        extraBufferCapacity = 64
    )
    private val _statuses = MutableSharedFlow<AirQualityReading>(
        extraBufferCapacity = 64
    )
    // Public read-only streams for ViewModels
    val readings = _readings.asSharedFlow()
    val statuses = _statuses.asSharedFlow()
    private val _latestStatuses = MutableStateFlow<Map<String, AirQualityReading>>(emptyMap())
    val latestStatuses = _latestStatuses.asStateFlow()
    private val _heartbeats = MutableStateFlow<Map<String, Long>>(emptyMap())
    val heartbeats = _heartbeats.asStateFlow()
    private val _benchmarkMessages = MutableSharedFlow<Triple<String, String, Long>>(extraBufferCapacity = 4096)
    val benchmarkMessages = _benchmarkMessages.asSharedFlow()
    private val _latestReadings =
        MutableStateFlow<Map<String, Map<SensorType, SensorReading>>>(emptyMap())
    val latestReadings = _latestReadings.asStateFlow()

    fun connect(
        userName: String,
        password: String,
        onResult: (Boolean) -> Unit) {

        client.setCallback(object : MqttCallback {

            override fun connectionLost(cause: Throwable?) {
                Log.e("MQTT", "Connection lost", cause)
            }

            override fun messageArrived(
                topic: String?,
                message: MqttMessage?
            ) {
                val receivedAt = System.currentTimeMillis()
                if (topic != null && topic.startsWith("rooms/") && topic.contains("/benchmark/")) {
                    Log.d("MQTT", "Benchmark message arrived: $topic")
                    _benchmarkMessages.tryEmit(Triple(topic, message?.toString() ?: return, receivedAt))
                    return
                }
                // Split topic to three parts to decode message type and roomId
                val parts = topic?.split("/") ?: return
                val payload = message?.toString() ?: return
                // sanity check
                if (parts.size != 3 || parts[0] != "rooms") {
                    Log.d("MQTT", "Bad message topic")
                    return
                }

                val roomId = parts[1]


                try {
                    val json = JSONObject(payload)
                    val timestamp = json.getLong("timestamp")
                    when (parts[2]) {
                        "heartbeat" -> {
                            val now = System.currentTimeMillis()
                            // Retained messages may be old; live messages use local receipt time.
                            val seenAt = if (message.isRetained) minOf(timestamp, now) else now
                            _heartbeats.update { it + (roomId to seenAt) }
                        }
                        "status" -> {
                            val airQualityStatus =
                                AirQualityStatus.valueOf(json.getString("status"))

                            val reading = AirQualityReading(
                                roomId,
                                airQualityStatus,
                                timestamp
                            )
                            _latestStatuses.update { it + (roomId to reading) }
                            _statuses.tryEmit(reading)
                        }
                        "readings" -> {
                            for (sensorType in SensorType.entries) {
                                val key = sensorType.name.lowercase()

                                if (!json.has(key)) continue

                                val sensorValue = if (json.isNull(key)) {
                                    null
                                } else {
                                    json.getDouble(key).toFloat()
                                }

                                val reading = SensorReading(
                                    roomId,
                                    sensorType,
                                    sensorValue,
                                    timestamp
                                )
                                _latestReadings.update { rooms ->
                                    rooms + (roomId to (rooms[roomId].orEmpty() + (sensorType to reading)))
                                }
                                _readings.tryEmit(reading)
                            }
                        }
                    }
                } catch (e: Exception) {
                    Log.e("MQTT", "Invalid message on topic $topic", e)
                }

            }

            override fun deliveryComplete(token: IMqttDeliveryToken?) {
                Log.d("MQTT", "Message delivery complete")
            }
        })

        val options = MqttConnectOptions().apply {
            this.userName = userName
            this.password = password.toCharArray()
            isCleanSession = true
        }

        client.connect(
            options,
            null,
            object : IMqttActionListener {
                override fun onSuccess(token: IMqttToken?) {
                    Log.i("MQTT", "Connected to EMQX cloud.")
                    onResult(true)
                }

                override fun onFailure(
                    token: IMqttToken?,
                    exception: Throwable?
                ) {
                    Log.e("MQTT", "MQTT connection failed.", exception)
                    onResult(false)
                }
            }
        )
    }

    fun subscribe(topic: String) {

        client.subscribe(
            topic,
            0, // QOS, send at most once, dont care whether received
            null,
            object : IMqttActionListener {

                override fun onSuccess(token: IMqttToken?) {
                    Log.i("MQTT","Subscribed to: $topic")
                }

                override fun onFailure(
                    token: IMqttToken?,
                    excepion: Throwable?
                ) {
                    Log.i("MQTT","Subscribe failed.")
                }
            }
        )
    }

    fun unsubscribe(topic: String) {
        client.unsubscribe(
            topic,
            null,
            object : IMqttActionListener {
                override fun onSuccess(token: IMqttToken?) {
                    Log.i("MQTT","Unsubscribed from: $topic")
                }

                override fun onFailure(
                    token: IMqttToken?,
                    exception: Throwable?
                ) {
                    Log.e("MQTT", "Unsubscribe failed: $topic", exception)
                }
            }
        )
    }

    fun publish(topic: String, message: String) {
        val mqttMessage = MqttMessage(
            message.toByteArray()
        )

        mqttMessage.qos = 0 // QOS, send at most once, don't care if received or not

        client.publish(topic, mqttMessage)
    }
}
