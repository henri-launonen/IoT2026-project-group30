package com.iot2026.app

import android.app.Application
import com.iot2026.app.data.mqtt.MqttManager

class IotApplication : Application() {
    // Create mqttManager when it is first needed, and reuse the same instance
    val mqttManager by lazy { MqttManager() }
}