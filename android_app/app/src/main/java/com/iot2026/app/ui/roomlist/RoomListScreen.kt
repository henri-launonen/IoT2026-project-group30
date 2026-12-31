package com.iot2026.app.ui.roomlist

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
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.iot2026.app.ui.components.TrafficLight
import com.iot2026.app.ui.components.roomIdComparator
import com.iot2026.app.data.model.AirQualityReading
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * The main screen of the application. Displays a list of rooms that are either active or retained
 * in the MQTT broker.
 * The UI was developed with AI assistance
 */
@Composable
fun RoomListScreen(
    heartbeats: Map<String, Long>,
    currentTime: Long,
    roomStatuses: Map<String, AirQualityReading>,
    onRoomClick: (String) -> Unit,
    onBenchmark: () -> Unit
) {
    Column(
        modifier = Modifier.fillMaxSize().padding(24.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Text(
            text = "Rooms",
            style = MaterialTheme.typography.headlineLarge
        )
        androidx.compose.material3.Button(onClick = onBenchmark) { Text("Benchmark") }
        if (roomStatuses.isEmpty()) {
            Text("Waiting for room status updates…")
        } else {
            LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                items(roomStatuses.keys.sortedWith(roomIdComparator), key = { it }) { roomId ->
                    val reading = roomStatuses.getValue(roomId)
                    Card(
                        onClick = { onRoomClick(roomId) },
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth().padding(16.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Column {
                                // If > 30 s since last heartbeat, consider a room offline
                                if (heartbeats[roomId]?.let { currentTime - it <= 30_000 } != true) {
                                    Text(
                                        text = "Room $roomId (Offline)",
                                        style = MaterialTheme.typography.titleLarge
                                    )
                                } else {
                                    Text(
                                        text = "Room $roomId",
                                        style = MaterialTheme.typography.titleLarge
                                    )
                                }
                                val formatted = remember(reading.timestamp) {
                                    SimpleDateFormat("HH.mm, dd/MM/yyyy", Locale.getDefault()).format(Date(reading.timestamp))
                                }
                                Text(
                                    text = "Latest update: $formatted",
                                    style = MaterialTheme.typography.bodySmall
                                )
                            }
                            TrafficLight(status = reading.airQualityStatus)
                        }
                    }
                }
            }
        }
    }
}
