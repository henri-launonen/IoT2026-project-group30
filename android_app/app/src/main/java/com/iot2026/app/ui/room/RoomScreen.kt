package com.iot2026.app.ui.room

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.iot2026.app.data.model.AirQualityReading
import com.iot2026.app.data.model.SensorReading
import com.iot2026.app.data.model.SensorType
import com.iot2026.app.ui.components.TrafficLight
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Provides a more in-depth view of a room's sensor readings.
 * The UI was developed with AI assistance
 */
@Composable
fun RoomScreen(
    heartbeat: Long?,
    currentTime: Long,
    roomId: String,
    status: AirQualityReading?,
    readings: List<SensorReading>,
    onBack: () -> Unit,
    onOpenRoom: (String) -> Unit,
    onCloseRoom: (String) -> Unit
) {
    // Keep the readings subscription active only while this screen is visible
    DisposableEffect(roomId) {
        onOpenRoom(roomId)

        onDispose {
            onCloseRoom(roomId)
        }
    }
    Column(
        modifier = Modifier.fillMaxSize().padding(24.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        TextButton(onClick = onBack) {
            Text("Back to rooms")
        }
        Text(
            text = "Room $roomId",
            style = MaterialTheme.typography.headlineLarge
        )
        // If > 30 s since last heartbeat, consider a room offline
        if (heartbeat?.let { currentTime - it <= 30_000 } != true) {
            Text(
                text = "Offline: No heartbeat in 30 seconds.",
                style = MaterialTheme.typography.titleLarge
            )
        }
        if (status != null) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                Text(
                    text = status.airQualityStatus.name.lowercase().replaceFirstChar { it.uppercase() },
                    style = MaterialTheme.typography.titleLarge
                )
                TrafficLight(status.airQualityStatus)
            }
        } else {
            Text("Waiting for status updates…")
        }
        Text(
            text = "Sensor readings",
            style = MaterialTheme.typography.titleLarge
        )
        if (readings.isEmpty()) {
            Text("Waiting for sensor readings…")
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f, fill = false),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                items(readings.sortedBy { it.sensorType.ordinal }, key = { it.sensorType }) { reading ->
                    Card(modifier = Modifier.fillMaxWidth()) {
                        Row(
                            modifier = Modifier.fillMaxWidth().padding(16.dp),
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Text(sensorName(reading.sensorType))
                            Text(
                                reading.sensorValue?.let { "$it ${sensorUnit(reading.sensorType)}" }
                                    ?: "Inactive"
                            )
                        }
                    }
                }
            }
        }
        status?.let { currentStatus ->
            val formatted = remember(currentStatus.timestamp) {
                SimpleDateFormat("HH.mm, dd/MM/yyyy", Locale.getDefault()).format(Date(currentStatus.timestamp))
            }
            Text(
                text = "Latest update: $formatted",
                style = MaterialTheme.typography.bodySmall
            )
        }
    }
}

private fun sensorName(type: SensorType): String = when (type) {
    SensorType.TEMPERATURE -> "Temperature"
    SensorType.HUMIDITY -> "Humidity"
    SensorType.CO2 -> "CO₂"
    SensorType.CO -> "CO"
    SensorType.PM25 -> "PM2.5"
    SensorType.PM10 -> "PM10"
}

private fun sensorUnit(type: SensorType): String = when (type) {
    SensorType.TEMPERATURE -> "°C"
    SensorType.HUMIDITY -> "%"
    SensorType.CO2, SensorType.CO -> "ppm"
    SensorType.PM25, SensorType.PM10 -> "µg/m³"
}
