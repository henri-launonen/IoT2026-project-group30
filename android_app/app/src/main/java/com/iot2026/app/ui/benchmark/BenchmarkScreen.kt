package com.iot2026.app.ui.benchmark

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.iot2026.app.ui.components.roomIdComparator

data class BenchmarkScenario(val id: Int, val payloadBytes: Int, val intervalMs: Int)

/**
 * This screen lets the user start a benchmark for evaluation.
 * 1. select the benchmark scenario
 * 2. select rooms that should participate
 * AI is used to code the UI
 */
@Composable
fun BenchmarkScreen(
    heartbeats: Map<String, Long>,
    roomIds: Set<String>,
    currentTime: Long,
    onBack: () -> Unit,
    onStart: (BenchmarkScenario, Set<String>) -> Unit
) {
    val scenarios = remember {
        listOf(128, 512).flatMap { payloadBytes ->
            listOf(2000, 500, 100, 50).map { interval -> payloadBytes to interval }
        }.mapIndexed { index, (payloadBytes, interval) ->
            BenchmarkScenario(index + 1, payloadBytes, interval)
        }
    }
    var selected by rememberSaveable { mutableIntStateOf(1) }
    var choosingRooms by rememberSaveable { mutableStateOf(false) }
    var selectedRooms by remember { mutableStateOf(setOf<String>()) }
    var requested by remember { mutableStateOf(false) }
    val online = heartbeats.filterValues { currentTime - it <= 30_000 }.keys
    val validSelection = selectedRooms.intersect(online).intersect(roomIds)

    Column(
        Modifier.fillMaxSize().padding(24.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        TextButton(onClick = {
            if (choosingRooms) {
                choosingRooms = false
                requested = false
            } else onBack()
        }) { Text(if (choosingRooms) "Back to tests" else "Back to rooms") }
        Text("Benchmark", style = MaterialTheme.typography.headlineLarge)
        if (!choosingRooms) {
            Text("Select a test scenario")
            LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(scenarios, key = { it.id }) { scenario ->
                    Card(onClick = { selected = scenario.id }) {
                        Row(Modifier.fillMaxWidth().padding(12.dp)) {
                            RadioButton(selected = selected == scenario.id, onClick = { selected = scenario.id })
                            Column(Modifier.padding(start = 12.dp)) {
                                Text("Test ${scenario.id}")
                                Text(
                                    text = "${scenario.payloadBytes} byte payload – ${scenario.intervalMs} ms interval",
                                    style = MaterialTheme.typography.bodyMedium,
                                    maxLines = 1
                                )
                            }
                        }
                    }
                }
            }
            Button(onClick = { choosingRooms = true }, modifier = Modifier.fillMaxWidth()) {
                Text("Confirm test")
            }
        } else {
            Text("Select rooms for test $selected")
            LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(roomIds.sortedWith(roomIdComparator), key = { it }) { roomId ->
                    val available = roomId in online
                    val toggle = {
                        selectedRooms = if (roomId in selectedRooms) selectedRooms - roomId else selectedRooms + roomId
                        requested = false
                    }
                    Card(onClick = toggle, enabled = available) {
                        Row(Modifier.fillMaxWidth().padding(12.dp)) {
                            Checkbox(checked = roomId in validSelection, onCheckedChange = { toggle() }, enabled = available)
                            Text("Room $roomId – ${if (available) "Online" else "Offline"}", Modifier.padding(start = 12.dp))
                        }
                    }
                }
            }
            // Start the benchmark; MainActivity displays results when the phase changes
            Button(
                onClick = {
                    onStart(scenarios.first { it.id == selected }, validSelection.toSet())
                    requested = true
                },
                enabled = validSelection.isNotEmpty() && !requested,
                modifier = Modifier.fillMaxWidth()
            ) { Text("Confirm and start test") }
            if (requested) Text("test requested")
        }
    }
}