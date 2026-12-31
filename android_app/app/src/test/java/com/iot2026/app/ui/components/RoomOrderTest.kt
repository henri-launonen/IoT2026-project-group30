package com.iot2026.app.ui.components

import org.junit.Assert.assertEquals
import org.junit.Test

class RoomOrderTest {
    @Test
    fun `numeric room IDs use numeric order`() {
        val roomIds = listOf("1", "10", "2", "9")

        assertEquals(
            listOf("1", "2", "9", "10"),
            roomIds.sortedWith(roomIdComparator)
        )
    }

    @Test
    fun `alphanumeric room IDs use natural order`() {
        val roomIds = listOf("room10", "room2", "room1")

        assertEquals(
            listOf("room1", "room2", "room10"),
            roomIds.sortedWith(roomIdComparator)
        )
    }

    @Test
    fun `large numeric portions do not overflow`() {
        val roomIds = listOf("room100000000000000000000", "room10", "room2")

        assertEquals(
            listOf("room2", "room10", "room100000000000000000000"),
            roomIds.sortedWith(roomIdComparator)
        )
    }
}
