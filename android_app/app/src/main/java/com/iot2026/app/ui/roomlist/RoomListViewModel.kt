package com.iot2026.app.ui.roomlist

import androidx.lifecycle.ViewModel
import com.iot2026.app.data.mqtt.MqttManager

/**
 * Simple viewmodel for the room list.
 */
class RoomListViewModel(private val mqttManager: MqttManager) : ViewModel() {
    val roomStatuses = mqttManager.latestStatuses
    val heartbeats = mqttManager.heartbeats

    // On creation, subscribe to statuses and heartbeats
    init {
        mqttManager.subscribe("rooms/+/status")
        mqttManager.subscribe("rooms/+/heartbeat")
    }
}
