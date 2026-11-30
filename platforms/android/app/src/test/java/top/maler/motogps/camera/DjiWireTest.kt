package top.maler.motogps.camera

import org.junit.Assert.*
import org.junit.Test
import top.maler.motogps.app.RoundDisplayPage

class DjiWireTest {
    @Test fun publishedPacketSurvivesFragmentationAndBadChecksum() {
        val wire = "aa1b000100000000050057ee1d04000033ff0a01473936f4fae1d0"
            .chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        val broken = wire.clone().also { it[17] = (it[17].toInt() xor 1).toByte() }
        val found = mutableListOf<DjiWire>()
        val partial = DjiWire.consume(broken + wire.copyOfRange(0,13), found::add)
        assertTrue(found.isEmpty())
        val tail = DjiWire.consume(partial + wire.copyOfRange(13,wire.size) + wire, found::add)
        assertTrue(tail.isEmpty())
        assertEquals(2,found.size)
        assertArrayEquals(wire,found.first().encode())
    }

    @Test fun preRecordingRequiresConfirmedIdleTelemetryAndANegotiatedPeer() {
        val camera = CameraStatus(brand=1, state=3, preRecording=true, token=42)
        val legacy = 1L shl 10
        val current = legacy or (1L shl 13)
        assertEquals("预录中",camera.description)
        assertFalse(camera.recording)
        assertEquals(3,camera.wireState(legacy))
        assertEquals(12,camera.wireState(current))
        assertEquals(3,camera.copy(preRecording=false).wireState(current))
        assertEquals(4,camera.copy(state=4).wireState(current))
        assertEquals(5,camera.copy(state=5).wireState(current))
    }

    @Test fun oldPageOrderRetainsHiddenPagesAndAppendsCamera() {
        val rows=RoundDisplayPage.read("3,-1,2")
        assertEquals(listOf(3,1,2,4),rows.map { it.page.wireId })
        assertEquals(3 or (2 shl 2),RoundDisplayPage.pack(rows,legacy=true))
        assertEquals(3 or (2 shl 3) or (4 shl 6),RoundDisplayPage.pack(rows,legacy=false))
    }
}
