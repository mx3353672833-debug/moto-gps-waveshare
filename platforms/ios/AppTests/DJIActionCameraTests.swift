import XCTest
@testable import MOTO_GPS

final class DJIActionCameraTests: XCTestCase {
    func testPublishedFrameUsesBothChecksumsAndHandlesFragmentation() throws {
        // Published DJI R SDK example for switching into Hyperlapse mode.
        let fixture: [UInt8] = [
            0xAA, 0x1B, 0, 1, 0, 0, 0, 0, 5, 0, 0x57, 0xEE, 0x1D, 4,
            0, 0, 0x33, 0xFF, 0x0A, 1, 0x47, 0x39, 0x36, 0xF4, 0xFA, 0xE1, 0xD0
        ]
        var corrupt = fixture
        corrupt[17] ^= 1
        var incoming = [0x80, 0x82] + corrupt + fixture.prefix(13)
        XCTAssertNil(DJIActionPacket.read(from: &incoming))
        incoming += fixture.suffix(from: 13)
        incoming += fixture
        let packet = try XCTUnwrap(DJIActionPacket.read(from: &incoming))
        XCTAssertEqual(packet.set, 0x1D)
        XCTAssertEqual(packet.command, 4)
        XCTAssertEqual(packet.sequence, 5)
        XCTAssertEqual(packet.bytes, fixture)
        XCTAssertEqual(DJIActionPacket.read(from: &incoming), packet)
        XCTAssertTrue(incoming.isEmpty)
    }

    func testTelemetryDistinguishesCameraRecordingFromPhotosAndPreRecording() throws {
        var payload = [UInt8](repeating: 0, count: 38)
        payload[0] = 1
        payload[1] = 3
        payload[5] = 5
        payload[6] = 1
        payload[29] = 1
        payload[37] = 83
        let recording = try XCTUnwrap(DJIActionTelemetry(data: payload))
        XCTAssertEqual(recording.phase, .recording)
        XCTAssertEqual(recording.elapsedSeconds, 261)
        XCTAssertEqual(recording.batteryPercent, 83)

        payload[1] = 5
        let preRecording = try XCTUnwrap(DJIActionTelemetry(data: payload))
        XCTAssertEqual(preRecording.phase, .ready)
        XCTAssertNil(preRecording.elapsedSeconds)

        payload[0] = 5
        payload[1] = 3
        payload[29] = 5
        payload[37] = 0xFF
        let photo = try XCTUnwrap(DJIActionTelemetry(data: payload))
        XCTAssertEqual(photo.phase, .unavailable)
        XCTAssertNil(photo.elapsedSeconds)
        XCTAssertNil(photo.batteryPercent)
        XCTAssertNil(DJIActionTelemetry(data: Array(payload.prefix(6))))
        payload[0] = 1
        payload[1] = 5
        // Observed on an Osmo Action 4: next_mode stayed 0 throughout
        // pre-buffering, actual recording and the return to preview.
        payload[29] = 0
        let actual = try XCTUnwrap(DJIActionTelemetry(data: payload))
        XCTAssertEqual(actual.phase, .ready)
        XCTAssertTrue(actual.preRecording)
        let legacy = try XCTUnwrap(DJIActionTelemetry(data: Array(payload.prefix(31))))
        XCTAssertEqual(legacy.phase, .ready)
        XCTAssertTrue(legacy.preRecording)
        XCTAssertNil(legacy.batteryPercent)
        XCTAssertNil(legacy.elapsedSeconds)
    }

    func testRecordingIndicatorRequiresActualCameraState() {
        let buffered = ActionCameraDisplayState(brand: .dji, snapshot: .init(name: "DJI", phase: .ready, isPreRecording: true), token: 1)
        XCTAssertEqual(buffered.makeWireInput(supportsPreRecording: true).state, .preRecording)
        XCTAssertEqual(buffered.makeWireInput(supportsPreRecording: false).state, .idle)
        XCTAssertTrue(ActionCameraSnapshot(name: "DJI", phase: .recording).confirmedRecording)
        XCTAssertTrue(ActionCameraSnapshot(name: "DJI", phase: .recordingCommandFailed).confirmedRecording)
        XCTAssertFalse(ActionCameraSnapshot(name: "DJI", phase: .ready, isPreRecording: true).confirmedRecording)
        XCTAssertFalse(ActionCameraSnapshot(name: "Insta360", phase: .recording, statusFromCommand: true).confirmedRecording)
        XCTAssertFalse(ActionCameraSnapshot(name: "DJI", phase: .statusUnknown).confirmedRecording)
    }

    func testSavedThreePageLayoutMigratesWithoutChangingHiddenPages() throws {
        let suite = "Glimpse.DisplayTest." + UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(Data(#"{"order":[3,1,2],"hidden":[1]}"#.utf8), forKey: "MotoGPS.RoundDisplayPages.v1")
        let pages = RoundDisplayPages.load(from: defaults)
        XCTAssertEqual(pages.order, [.music, .speed, .compass, .camera])
        XCTAssertEqual(pages.hidden, [.speed])
        XCTAssertEqual(pages.packed, 3 | (2 << 2))
        XCTAssertEqual(pages.extendedOrder, 3 | (2 << 3) | (4 << 6))
    }

    func testPairingAndRecordingCommandsExplicitlyRepresentRequestedAction() {
        let identity = Array(UInt8(0)..<UInt8(16))
        let firstPairing = DJIActionPacket.pairingData(identity: identity, code: 1234, known: false)
        XCTAssertEqual(firstPairing.count, 33)
        XCTAssertEqual(Array(firstPairing[5...20]), identity)
        XCTAssertEqual(firstPairing[26], 1)
        XCTAssertEqual(DJIActionPacket.word(firstPairing, offset: 27), 1234)
        XCTAssertEqual(DJIActionPacket.pairingData(identity: identity, code: 1234, known: true)[26], 0)
        XCTAssertEqual(DJIActionPacket.recordingData(start: true, receiver: [0, 0, 0xFF, 0x33]), [0, 0, 0xFF, 0x33, 0, 0, 0, 0, 0])
        XCTAssertEqual(DJIActionPacket.recordingData(start: false, receiver: [0, 0, 0xFF, 0x33]), [0, 0, 0xFF, 0x33, 1, 0, 0, 0, 0])
    }
}
