package com.iot2026.app.ui.benchmark

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.iot2026.app.data.benchmark.BenchmarkResult
import com.iot2026.app.ui.components.roomIdComparator
import java.util.Locale

/**
 * This screen displays the results and progress of a benchmark.
 * UI was developed with AI assistance
 */
@Composable
fun BenchmarkResultsScreen(results: List<BenchmarkResult>, phase: String, onBack: () -> Unit) {
    val aggregate = aggregateStats(results)
    val showThroughput = phase == "finished"
    val sortedResults = results.sortedWith { left, right ->
        roomIdComparator.compare(left.roomId, right.roomId)
    }
    Column(Modifier.fillMaxSize().padding(24.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        TextButton(onClick = onBack) { Text("Back to tests") }
        Text("Benchmark results", style = MaterialTheme.typography.headlineLarge)
        Text(when (phase) {
            "starting" -> "Waiting for first message…"
            "running" -> "Receiving messages…"
            "finishing" -> "Benchmark window ended. Waiting for remaining messages…"
            "error" -> "Benchmark failed or timed out"
            else -> "Benchmark finished"
        })
        LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp)) {
            if (aggregate != null) {
                item {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text("All rooms (average)", style = MaterialTheme.typography.titleLarge)
                            Text("Rooms: ${aggregate.roomCount}")
                            Text("Received: ${format(aggregate.received)} / ${aggregate.sent?.let { format(it) } ?: "unknown"} sent")
                            if (showThroughput) {
                                Text("Throughput: ${format(aggregate.throughput)} msg/s")
                            }
                            Text("Mean latency: ${aggregate.meanLatencyMs?.let { format(it) + " ms" } ?: "Waiting"}")
                            Text("Delivery: ${aggregate.deliveryPercent?.let { format(it) + "%" } ?: "Waiting"}")
                        }
                    }
                }
            }
            items(sortedResults, key = { it.roomId }) { result ->
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Text("Room ${result.roomId}", style = MaterialTheme.typography.titleLarge)
                        Text("Received: ${result.received} / ${result.sent ?: "unknown"} sent")
                        if (showThroughput) {
                            Text("Throughput: ${format(result.throughput)} msg/s")
                        }
                        Text("Mean latency: ${result.meanLatencyMs?.let { format(it) + " ms" } ?: "Waiting"}")
                        Text("Delivery: ${result.deliveryPercent?.let { format(it) + "%" } ?: "Waiting"}")
                    }
                }
            }
        }
    }
}

private fun format(value: Double) = String.format(Locale.getDefault(), "%.2f", value)

private data class AggregateStats(
    val roomCount: Int,
    val received: Double,
    val sent: Double?,
    val throughput: Double,
    val meanLatencyMs: Double?,
    val deliveryPercent: Double?
)

private fun aggregateStats(results: List<BenchmarkResult>): AggregateStats? {
    if (results.isEmpty()) return null
    return AggregateStats(
        roomCount = results.size,
        received = results.sumOf { it.received.toDouble() } / results.size,
        sent = results.mapNotNull { it.sent?.toDouble() }.averageOrNull(),
        throughput = results.sumOf { it.throughput } / results.size,
        meanLatencyMs = results.mapNotNull { it.meanLatencyMs }.averageOrNull(),
        deliveryPercent = results.mapNotNull { it.deliveryPercent }.averageOrNull()
    )
}

private fun List<Double>.averageOrNull(): Double? =
    if (isEmpty()) null else average()