package com.iot2026.app.ui.room

import androidx.lifecycle.ViewModel
import com.iot2026.app.data.mqtt.MqttManager

/**
 * A very basic viewmodel for RoomScreen. Contains the subscription calls that are called
 * when room view is opened.
 */
class RoomViewModel(private val mqttManager: MqttManager) : ViewModel() {
    val roomStatuses = mqttManager.latestStatuses
    val roomReadings = mqttManager.latestReadings

    // To save on traffic, subscribe to sensor readings only on opening a room.
    fun openRoom(roomId: String) {
        mqttManager.subscribe("rooms/$roomId/readings")
    }

    fun closeRoom(roomId: String) {
        mqttManager.unsubscribe("rooms/$roomId/readings")
    }
}
