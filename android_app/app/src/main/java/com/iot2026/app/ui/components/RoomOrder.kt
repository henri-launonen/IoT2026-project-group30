package com.iot2026.app.ui.components

import java.math.BigInteger

/** Sorts room IDs so numeric IDs compare by value (2 before 10). Developed with AI. */
val roomIdComparator = Comparator<String> { left, right ->
    val leftParts = tokenizeRoomId(left)
    val rightParts = tokenizeRoomId(right)
    val commonParts = minOf(leftParts.size, rightParts.size)
    var result = 0

    for (index in 0 until commonParts) {
        val leftPart = leftParts[index]
        val rightPart = rightParts[index]
        val leftNumber = leftPart.number
        val rightNumber = rightPart.number
        result = when {
            leftNumber != null && rightNumber != null -> leftNumber.compareTo(rightNumber)
            leftNumber != null -> -1
            rightNumber != null -> 1
            else -> leftPart.text.compareTo(rightPart.text)
        }
        if (result != 0) break
    }

    when {
        result != 0 -> result
        leftParts.size != rightParts.size -> leftParts.size.compareTo(rightParts.size)
        else -> left.compareTo(right)
    }
}

private data class RoomIdPart(val text: String, val number: BigInteger?)

private fun tokenizeRoomId(value: String): List<RoomIdPart> {
    if (value.isEmpty()) return emptyList()
    val parts = mutableListOf<RoomIdPart>()
    var start = 0
    var numeric = value[0] in '0'..'9'

    for (index in 1 until value.length) {
        val currentNumeric = value[index] in '0'..'9'
        if (currentNumeric != numeric) {
            parts += makeRoomIdPart(value.substring(start, index), numeric)
            start = index
            numeric = currentNumeric
        }
    }
    parts += makeRoomIdPart(value.substring(start), numeric)
    return parts
}

private fun makeRoomIdPart(text: String, numeric: Boolean): RoomIdPart =
    RoomIdPart(text, if (numeric) BigInteger(text) else null)
