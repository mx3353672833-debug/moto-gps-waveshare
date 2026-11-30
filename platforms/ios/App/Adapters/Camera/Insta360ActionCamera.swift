import Foundation

@MainActor
final class Insta360ActionCamera {
    var onUpdate: ((ActionCameraSnapshot) -> Void)?

    private let client: Insta360OSCClient
    private let clock = ContinuousClock()
    private var monitor: Task<Void, Never>?
    private var camera: Insta360OSCClient.CameraInfo?
    private var batteryPercent: UInt8?
    private var pendingRecording: (recording: Bool, serialNumber: String, deadline: ContinuousClock.Instant)?
    private var confirmedRecording: Bool?
    private var acknowledgedRecording: Bool?
    private var canReadCaptureStatus = true
    private var recordingStarted: ContinuousClock.Instant?
    private var lastPoll: ContinuousClock.Instant?
    private var failedCommand: (recording: Bool, visibleUntil: ContinuousClock.Instant)?

    init(client: Insta360OSCClient = Insta360OSCClient()) {
        self.client = client
    }

    deinit {
        monitor?.cancel()
    }

    func connect() {
        guard monitor == nil else { return }
        monitor = Task { @MainActor [weak self] in
            while !Task.isCancelled {
                await self?.update()
                try? await Task.sleep(for: .milliseconds(1_200))
            }
        }
        publish(.connecting)
    }

    func disconnect() {
        monitor?.cancel()
        monitor = nil
        clearCamera()
        publish(.disconnected)
    }

    func setRecording(_ recording: Bool) {
        guard monitor != nil, let camera, pendingRecording == nil,
              !canReadCaptureStatus || confirmedRecording != recording, let lastPoll,
              lastPoll.duration(to: clock.now) < .seconds(6) else { return }
        pendingRecording = (recording, camera.serialNumber, clock.now.advanced(by: .seconds(4)))
        failedCommand = nil
        publish(recording ? .starting : .stopping)
    }

    private func update() async {
        if let lastPoll, lastPoll.duration(to: clock.now) >= .seconds(6) {
            clearCamera()
            publish(.connecting)
            guard !Task.isCancelled else { return }
        }

        do {
            // Every supported camera uses the same hotspot IP. A Wi-Fi
            // switch can change which camera answers without a network error.
            let currentCamera = try await client.identify()
            try Task.checkCancellation()
            if camera != currentCamera {
                let replacedCamera = camera != nil
                clearCamera()
                camera = currentCamera
                if replacedCamera {
                    publish(.connecting)
                    try Task.checkCancellation()
                }
            }

            let state = try await client.readState()
            try Task.checkCancellation()
            batteryPercent = state.batteryPercent
            if let pendingRecording, pendingRecording.serialNumber == currentCamera.serialNumber {
                try await performRecordingCommand(pendingRecording.recording, deadline: pendingRecording.deadline)
            }

            if canReadCaptureStatus {
                do {
                    let status = try await client.readRecordingStatus()
                    try Task.checkCancellation()
                    confirmedRecording = status
                } catch Insta360OSCClient.Failure.unsupportedStatusQuery {
                    try Task.checkCancellation()
                    canReadCaptureStatus = false
                } catch {
                    try Task.checkCancellation()
                    // An unsuccessful poll must not extend the previous camera status.
                    acknowledgedRecording = nil
                    confirmedRecording = nil
                }
            }
            if !canReadCaptureStatus {
                confirmedRecording = acknowledgedRecording
            }
            if let failedCommand, failedCommand.recording == confirmedRecording {
                self.failedCommand = nil
            }
            if confirmedRecording != true { recordingStarted = nil }
            lastPoll = clock.now
            if pendingRecording == nil { publish(currentPhase) }
        } catch {
            guard !Task.isCancelled else { return }
            clearCamera()
            publish(.unavailable)
        }
    }

    private func performRecordingCommand(_ recording: Bool, deadline: ContinuousClock.Instant) async throws {
        do {
            try await client.setRecording(recording, deadline: deadline)
            try Task.checkCancellation()
            acknowledgedRecording = recording
            recordingStarted = recording ? clock.now : nil
        } catch {
            try Task.checkCancellation()
            // A lost or rejected reply leaves the result uncertain until the
            // next camera status update. Do not retry a recording command.
            acknowledgedRecording = nil
            failedCommand = (recording, clock.now.advanced(by: .seconds(4)))
        }
        pendingRecording = nil
    }

    private var currentPhase: ActionCameraPhase {
        guard let confirmedRecording else { return .statusUnknown }
        let failed = failedCommand.map {
            $0.recording != confirmedRecording && clock.now < $0.visibleUntil
        } ?? false
        if confirmedRecording { return failed ? .recordingCommandFailed : .recording }
        return failed ? .commandFailed : .ready
    }

    private func publish(_ phase: ActionCameraPhase) {
        let elapsedSeconds = recordingStarted.map { start in
            UInt16(clamping: start.duration(to: clock.now).components.seconds)
        }
        onUpdate?(ActionCameraSnapshot(
            name: camera?.name ?? "Insta360",
            phase: phase,
            elapsedSeconds: elapsedSeconds,
            batteryPercent: batteryPercent,
            statusFromCommand: !canReadCaptureStatus && acknowledgedRecording != nil
        ))
    }

    private func clearCamera() {
        camera = nil
        batteryPercent = nil
        pendingRecording = nil
        confirmedRecording = nil
        acknowledgedRecording = nil
        canReadCaptureStatus = true
        recordingStarted = nil
        lastPoll = nil
        failedCommand = nil
    }
}

// Insta360's public OSC API: https://insta360develop.github.io/Insta360-Developer_Docs/en/x/osc/api/
struct Insta360OSCClient {
    struct CameraInfo: Decodable, Equatable {
        let manufacturer: String
        let model: String
        let serialNumber: String

        var name: String? {
            let manufacturer = Self.normalized(manufacturer)
            guard ["arashivision", "arashivisioninc", "insta360"].contains(manufacturer),
                  !serialNumber.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return nil }

            let model = Self.normalized(model)
            let suffix = model.hasPrefix("insta360") ? String(model.dropFirst("insta360".count)) : model
            switch suffix {
            case "onex": return "Insta360 ONE X"
            case "one2", "onex2", "x2": return "Insta360 ONE X2"
            case "oner": return "Insta360 ONE R"
            case "oners": return "Insta360 ONE RS"
            case "x3", "onex3": return "Insta360 X3"
            case "x4": return "Insta360 X4"
            case "x4air": return "Insta360 X4 Air"
            case "x5": return "Insta360 X5"
            case "x6": return "Insta360 X6"
            default: return nil
            }
        }

        private static func normalized(_ value: String) -> String {
            value.lowercased().filter { $0.isASCII && ($0.isLetter || $0.isNumber) }
        }
    }

    struct CameraState: Decodable {
        struct Fields: Decodable {
            let batteryLevel: Double?
        }

        let state: Fields

        var batteryPercent: UInt8? {
            guard let level = state.batteryLevel, (0...1).contains(level) else { return nil }
            return UInt8((level * 100).rounded())
        }
    }

    enum Failure: Error {
        case unrecognizedCamera
        case invalidResponse
        case unsupportedStatusQuery
        case cameraError(String?)
        case expiredCommand
        case commandTimedOut
    }

    private struct Command: Encodable {
        struct Parameters: Encodable {
            var optionNames: [String]?
            var options: [String: String]?
        }

        let name: String
        var parameters: Parameters?
    }

    private struct StatusRequest: Encodable {
        let id: String
    }

    private struct CommandResponse: Decodable {
        struct Result: Decodable {
            let options: Options?
        }

        struct Options: Decodable {
            let captureMode: String?
            let captureStatus: String?
        }

        struct CameraError: Decodable {
            let code: String?
        }

        let name: String?
        let state: String?
        let id: String?
        let results: Result?
        let error: CameraError?
    }

    private final class LocalHTTPDelegate: NSObject, URLSessionTaskDelegate {
        func urlSession(
            _ session: URLSession, task: URLSessionTask,
            willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest,
            completionHandler: @escaping @Sendable (URLRequest?) -> Void
        ) {
            completionHandler(nil)
        }
    }

    private let session: URLSession

    init(session: URLSession? = nil) {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.allowsCellularAccess = false
        configuration.requestCachePolicy = .reloadIgnoringLocalCacheData
        configuration.httpMaximumConnectionsPerHost = 1
        configuration.timeoutIntervalForRequest = 3
        configuration.timeoutIntervalForResource = 5
        configuration.connectionProxyDictionary = [:]
        self.session = session ?? URLSession(configuration: configuration, delegate: LocalHTTPDelegate(), delegateQueue: nil)
    }

    func identify() async throws -> CameraInfo {
        let info: CameraInfo = try await request("/osc/info")
        guard info.name != nil else { throw Failure.unrecognizedCamera }
        return info
    }

    func readState() async throws -> CameraState {
        try await request("/osc/state", body: Data())
    }

    func readRecordingStatus() async throws -> Bool? {
        let response: CommandResponse
        do {
            response = try await execute(Command(name: "camera.getOptions", parameters: .init(
                optionNames: ["captureStatus", "captureMode"]
            )))
        } catch Failure.cameraError(let code) where code == "invalidParameterName" || code == "unknownCommand" {
            throw Failure.unsupportedStatusQuery
        }

        guard let options = response.results?.options, let status = options.captureStatus else {
            throw Failure.unsupportedStatusQuery
        }
        switch status {
        case "idle": return false
        case "shooting" where options.captureMode == "video": return true
        default: return nil
        }
    }

    func setRecording(_ recording: Bool, deadline: ContinuousClock.Instant? = nil) async throws {
        if recording {
            _ = try await execute(Command(name: "camera.setOptions", parameters: .init(
                options: ["captureMode": "video"]
            )), deadline: deadline)
        }
        _ = try await execute(Command(name: recording ? "camera.startCapture" : "camera.stopCapture"), deadline: deadline)
    }

    private func execute(_ command: Command, deadline: ContinuousClock.Instant? = nil) async throws -> CommandResponse {
        if let deadline, ContinuousClock.now >= deadline { throw Failure.expiredCommand }
        var response: CommandResponse = try await request("/osc/commands/execute", body: JSONEncoder().encode(command))
        let statusDeadline = ContinuousClock.now.advanced(by: .seconds(8))
        while response.name == command.name && response.state == "inProgress" {
            guard let id = response.id, !id.isEmpty else { throw Failure.invalidResponse }
            guard ContinuousClock.now < statusDeadline else { throw Failure.commandTimedOut }
            try await Task.sleep(for: .seconds(1))
            response = try await request("/osc/commands/status", body: JSONEncoder().encode(StatusRequest(id: id)))
        }
        if response.state == "error" || response.error != nil {
            throw Failure.cameraError(response.error?.code?.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        guard response.name == command.name, response.state == "done" else { throw Failure.invalidResponse }
        return response
    }

    private func request<Response: Decodable>(_ path: String, body: Data? = nil) async throws -> Response {
        try Task.checkCancellation()
        var request = URLRequest(url: URL(string: "http://192.168.42.1\(path)")!)
        request.httpMethod = body == nil ? "GET" : "POST"
        request.httpBody = body
        request.setValue("application/json;charset=utf-8", forHTTPHeaderField: "Content-Type")
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        request.setValue("1", forHTTPHeaderField: "X-XSRF-Protected")
        let (data, reply) = try await session.data(for: request)
        try Task.checkCancellation()
        guard let http = reply as? HTTPURLResponse, data.count <= 16_384 else { throw Failure.invalidResponse }
        if (400..<600).contains(http.statusCode), let error = try? JSONDecoder().decode(CommandResponse.self, from: data),
           let details = error.error {
            throw Failure.cameraError(details.code?.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        guard http.statusCode == 200 else { throw Failure.invalidResponse }
        return try JSONDecoder().decode(Response.self, from: data)
    }
}
