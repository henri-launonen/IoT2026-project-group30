package com.iot2026.app.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import com.iot2026.app.data.model.AirQualityStatus

/** Displays the air-quality status as three traffic-light indicators. */
@Composable
fun TrafficLight(status: AirQualityStatus) {
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        val lights = listOf(
            AirQualityStatus.GREEN to Color(0xFF2E7D32),
            AirQualityStatus.YELLOW to Color(0xFFF9A825),
            AirQualityStatus.RED to Color(0xFFC62828)
        )
        for ((light, color) in lights) {
            Box(
                modifier = Modifier.size(18.dp).background(
                    color = if (status == light) color else color.copy(alpha = 0.1f),
                    shape = CircleShape
                )
            )
        }
    }
}
