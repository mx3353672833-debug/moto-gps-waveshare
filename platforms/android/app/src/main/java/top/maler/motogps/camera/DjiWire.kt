package top.maler.motogps.camera

/** DJI Osmo Remote packet layout and checksums used by the companion iOS implementation. */
internal data class DjiWire(val set: Int, val command: Int, val kind: Int, val sequence: Int, val body: ByteArray) {
    fun encode(): ByteArray {
        val bytes = ByteArray(18 + body.size)
        bytes[0] = 0xaa.toByte()
        fun put(offset: Int, value: Long, size: Int) {
            repeat(size) { bytes[offset + it] = (value ushr (8 * it)).toByte() }
        }
        put(1, bytes.size.toLong(), 2)
        bytes[3] = kind.toByte()
        put(8, sequence.toLong(), 2)
        put(10, crc(bytes, 10, 0xa001), 2)
        bytes[12] = set.toByte()
        bytes[13] = command.toByte()
        body.copyInto(bytes, 14)
        put(bytes.size - 4, crc(bytes, bytes.size - 4, 0xedb88320), 4)
        return bytes
    }

    companion object {
        fun word(data: ByteArray, i: Int) = (data[i].toInt() and 255) or ((data[i+1].toInt() and 255) shl 8)
        private fun crc(data: ByteArray, count: Int, polynomial: Long): Long {
            var value = 0x3aa3L
            for (i in 0 until count) {
                value = value xor (data[i].toLong() and 255)
                repeat(8) { value = (value ushr 1) xor (if (value and 1L != 0L) polynomial else 0) }
            }
            return value
        }

        fun consume(data: ByteArray, receive: (DjiWire) -> Unit): ByteArray {
            var pos = 0
            while (pos < data.size) {
                if (data[pos++] != 0xaa.toByte()) continue
                val start = pos - 1
                val remaining = data.copyOfRange(start, data.size)
                if (remaining.size < 12) return remaining
                val n = word(remaining, 1) and 1023
                if (n < 18 || remaining[4].toInt() != 0 || crc(remaining, 10, 0xa001) != word(remaining, 10).toLong()) continue
                if (remaining.size < n) return remaining
                val sum = word(remaining, n-4).toLong() or (word(remaining, n-2).toLong() shl 16)
                if (crc(remaining, n-4, 0xedb88320) != sum) continue
                receive(DjiWire(remaining[12].toInt() and 255, remaining[13].toInt() and 255,
                    remaining[3].toInt() and 255, word(remaining,8), remaining.copyOfRange(14,n-4)))
                pos = start + n
            }
            return byteArrayOf()
        }
    }
}
