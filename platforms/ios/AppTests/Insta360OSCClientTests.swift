import Foundation
import os
import XCTest
@testable import MOTO_GPS

final class Insta360OSCClientTests: XCTestCase {
    func testCameraIdentityAndBatteryComeFromCamera() async throws {
        let client = makeClient()
        let camera = try await client.identify()
        let state = try await client.readState()

        XCTAssertEqual(camera.name, "Insta360 ONE X2")
        XCTAssertEqual(state.batteryPercent, 77)
    }

    func testStartRequiresModeAndCameraCommandCompletion() async throws {
        try await makeClient().setRecording(true)
        try await makeClient().setRecording(false)
    }

    func testUnsupportedRecordingStatusIsDifferentFromIdle() async throws {
        do {
            _ = try await makeClient().readRecordingStatus()
            XCTFail("An unsupported option must leave recording status unknown")
        } catch Insta360OSCClient.Failure.unsupportedStatusQuery {
            // Insta360's reference response includes trailing whitespace in this code.
        }
    }

    func testDelayedModeChangeDoesNotSendExpiredStart() async throws {
        let client = makeClient(protocolClass: SlowModeInsta360HTTP.self)
        let deadline = ContinuousClock.now.advanced(by: .milliseconds(700))
        do {
            try await client.setRecording(true, deadline: deadline)
            XCTFail("Start must not be sent after the mode change outlives its command")
        } catch Insta360OSCClient.Failure.expiredCommand {
        }
    }

    @MainActor
    func testObservedRecordingWinsAfterStartReplyFails() async {
        FailedResponseInsta360HTTP.activelyRecording.withLock { $0 = false }
        let camera = Insta360ActionCamera(client: makeClient(protocolClass: FailedResponseInsta360HTTP.self))
        var phases: [ActionCameraPhase] = []
        let completed = expectation(description: "Read camera status after the lost Start reply")
        camera.onUpdate = { snapshot in
            phases.append(snapshot.phase)
            if snapshot.phase == .ready {
                camera.setRecording(true)
            } else if phases.count >= 4 {
                completed.fulfill()
            }
        }
        camera.connect()
        await fulfillment(of: [completed], timeout: 4)
        camera.onUpdate = nil
        camera.disconnect()

        XCTAssertEqual(phases, [.connecting, .ready, .starting, .recording])
    }

    @MainActor
    func testCameraSwapInvalidatesPendingCommand() async {
        SwappingInsta360HTTP.identifications.withLock { $0 = 0 }
        let camera = Insta360ActionCamera(client: makeClient(protocolClass: SwappingInsta360HTTP.self))
        var phases: [ActionCameraPhase] = []
        let reconnected = expectation(description: "New camera status starts as unknown")
        camera.onUpdate = { snapshot in
            phases.append(snapshot.phase)
            guard snapshot.phase == .statusUnknown else { return }
            if phases.count == 2 {
                camera.setRecording(true)
            } else if phases.count == 5 {
                reconnected.fulfill()
            }
        }
        camera.connect()
        await fulfillment(of: [reconnected], timeout: 4)
        camera.onUpdate = nil
        camera.disconnect()

        XCTAssertEqual(phases, [.connecting, .statusUnknown, .starting, .connecting, .statusUnknown])
    }

    private func makeClient(protocolClass: URLProtocol.Type = MockInsta360HTTP.self) -> Insta360OSCClient {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.protocolClasses = [protocolClass]
        return Insta360OSCClient(session: URLSession(configuration: configuration))
    }
}

private class MockInsta360HTTP: URLProtocol {
    var serialNumber: String { "IXE123" }
    var captureStatusResponse: String {
        #"{"name":"camera.getOptions","state":"error","error":{"code":"invalidParameterName "}}"#
    }
    var setVideoModeResponse: String { #"{"name":"camera.setOptions","state":"done"}"# }
    var startCaptureResponse: String? { #"{"name":"camera.startCapture","state":"done"}"# }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func stopLoading() {}

    override func startLoading() {
        guard request.url?.host == "192.168.42.1",
              request.value(forHTTPHeaderField: "X-XSRF-Protected") == "1",
              let url = request.url,
              let body = responseBody(path: url.path) else {
            client?.urlProtocol(self, didFailWithError: URLError(.badServerResponse))
            return
        }
        let reply = HTTPURLResponse(url: url, statusCode: 200, httpVersion: "HTTP/1.1", headerFields: nil)!
        client?.urlProtocol(self, didReceive: reply, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: Data(body.utf8))
        client?.urlProtocolDidFinishLoading(self)
    }

    private func responseBody(path: String) -> String? {
        switch (request.httpMethod, path) {
        case ("GET", "/osc/info"):
            return #"{"manufacturer":"Arashi Vision","model":"Insta360 One2","serialNumber":"\#(serialNumber)"}"#
        case ("POST", "/osc/state"):
            return #"{"state":{"_cardState":"pass","batteryLevel":0.77}}"#
        case ("POST", "/osc/commands/execute"):
            guard let data = commandData(),
                  let command = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let name = command["name"] as? String else { return nil }
            let parameters = command["parameters"] as? [String: Any]
            switch name {
            case "camera.getOptions":
                guard parameters?["optionNames"] as? [String] == ["captureStatus", "captureMode"] else { return nil }
                return captureStatusResponse
            case "camera.setOptions":
                guard (parameters?["options"] as? [String: String])?["captureMode"] == "video" else { return nil }
                return setVideoModeResponse
            case "camera.startCapture":
                return startCaptureResponse
            case "camera.stopCapture":
                return #"{"name":"camera.stopCapture","state":"inProgress","id":"42"}"#
            default:
                return nil
            }
        case ("POST", "/osc/commands/status"):
            guard let data = commandData(),
                  let command = try? JSONSerialization.jsonObject(with: data) as? [String: String],
                  let id = command["id"] else { return nil }
            switch id {
            case "42": return #"{"name":"camera.stopCapture","state":"done","results":{"fileUrls":["VID.mp4"]}}"#
            case "43": return #"{"name":"camera.setOptions","state":"done"}"#
            default: return nil
            }
        default:
            return nil
        }
    }

    private func commandData() -> Data? {
        if let data = request.httpBody { return data }
        guard let stream = request.httpBodyStream else { return nil }
        stream.open()
        defer { stream.close() }
        var data = Data()
        var buffer = [UInt8](repeating: 0, count: 512)
        while stream.hasBytesAvailable {
            let count = stream.read(&buffer, maxLength: buffer.count)
            guard count > 0 else { break }
            data.append(contentsOf: buffer.prefix(count))
        }
        return data
    }
}

private final class SwappingInsta360HTTP: MockInsta360HTTP {
    static let identifications = OSAllocatedUnfairLock(initialState: 0)

    override var serialNumber: String {
        Self.identifications.withLock { count in
            count += 1
            return count == 1 ? "IXE123" : "IXE456"
        }
    }
}

private final class SlowModeInsta360HTTP: MockInsta360HTTP {
    override var setVideoModeResponse: String { #"{"name":"camera.setOptions","state":"inProgress","id":"43"}"# }
}

private final class FailedResponseInsta360HTTP: MockInsta360HTTP {
    static let activelyRecording = OSAllocatedUnfairLock(initialState: false)

    override var startCaptureResponse: String? {
        Self.activelyRecording.withLock { $0 = true }
        return nil
    }

    override var captureStatusResponse: String {
        let status = Self.activelyRecording.withLock { $0 } ? "shooting" : "idle"
        return #"{"name":"camera.getOptions","state":"done","results":{"options":{"captureStatus":"\#(status)","captureMode":"video"}}}"#
    }
}
