import Combine
import Foundation

enum ActionCameraBrand: String, Codable, CaseIterable, Identifiable {
    case dji, insta360

    var id: Self { self }
    var name: String { self == .dji ? "DJI Osmo" : "Insta360" }
    var wireValue: MotoBLECameraBrand { self == .dji ? .dji : .insta360 }
}

enum ActionCameraPhase: Equatable {
    case disconnected, connecting, ready, recording, starting, stopping
    case unavailable, commandFailed, recordingCommandFailed, statusUnknown

    var title: String {
        switch self {
        case .disconnected: return "未连接"
        case .connecting: return "正在连接"
        case .ready: return "待录制"
        case .recording: return "录制中"
        case .starting: return "正在开始录像"
        case .stopping: return "正在停止录像"
        case .unavailable: return "相机不可用"
        case .commandFailed: return "开始录像失败"
        case .recordingCommandFailed: return "停止录像失败"
        case .statusUnknown: return "录像状态未知"
        }
    }

    var wireValue: MotoBLECameraRecordingState {
        switch self {
        case .disconnected: return .disconnected
        case .connecting: return .connecting
        case .ready: return .idle
        case .recording: return .recording
        case .starting: return .starting
        case .stopping: return .stopping
        case .unavailable: return .unavailable
        case .commandFailed: return .idleCommandFailed
        case .recordingCommandFailed: return .recordingCommandFailed
        case .statusUnknown: return .statusUnknown
        }
    }
}

struct ActionCameraSnapshot: Equatable {
    var name: String
    var phase: ActionCameraPhase
    var elapsedSeconds: UInt16? = nil
    var batteryPercent: UInt8? = nil
    var statusFromCommand = false
    var mode: String?
    var isPreRecording = false
    var restriction: String?
    var telemetryConnected = false

    var confirmedRecording: Bool {
        !statusFromCommand && (phase == .recording || phase == .recordingCommandFailed ||
            (phase == .stopping && elapsedSeconds != nil))
    }

    var statusTitle: String {
        if let restriction { return restriction }
        if isPreRecording && phase == .ready { return "预录中" }
        if statusFromCommand {
            if phase == .recording { return "上次操作：已开始录像" }
            if phase == .ready { return "上次操作：已停止录像" }
        }
        return phase.title
    }

    func canSetRecording(_ recording: Bool) -> Bool {
        switch phase {
        case .statusUnknown: return true
        case .ready: return recording || statusFromCommand
        case .recording: return !recording || statusFromCommand
        case .commandFailed: return recording
        case .recordingCommandFailed: return !recording
        default: return false
        }
    }
}

struct ActionCameraDisplayState: Equatable {
    var brand: ActionCameraBrand?
    var snapshot: ActionCameraSnapshot
    var token: UInt32

    func makeWireInput(supportsPreRecording: Bool) -> MotoBLEActionCameraStateInput {
        let input = MotoBLEActionCameraStateInput()
        input.brand = brand?.wireValue ?? .unknown
        switch (snapshot.statusFromCommand, snapshot.phase) {
        case (false, .ready) where snapshot.isPreRecording && supportsPreRecording:
            input.state = .preRecording
        case (true, .ready): input.state = .idleFromCommand
        case (true, .recording): input.state = .recordingFromCommand
        default: input.state = snapshot.phase.wireValue
        }
        input.batteryPercent = snapshot.batteryPercent ?? MotoBLEProtocolCodec.unknownCameraBatteryPercent
        input.elapsedSeconds = snapshot.elapsedSeconds.map(UInt32.init) ?? MotoBLEProtocolCodec.unknownCameraElapsedSeconds
        input.cameraToken = token
        input.cameraName = String(decoding: snapshot.name.utf8.filter { (32...126).contains($0) }.prefix(31), as: UTF8.self)
        if input.cameraName.isEmpty { input.cameraName = brand?.name ?? "" }
        return input
    }
}

@MainActor
final class ActionCameraController: ObservableObject {
    @Published private(set) var brand: ActionCameraBrand?
    @Published private(set) var snapshot = ActionCameraSnapshot(name: "", phase: .disconnected)
    @Published private(set) var djiCandidates: [DJICameraCandidate] = []
    @Published private(set) var isScanning = false
    @Published private(set) var djiPairingCode: String?
    @Published private(set) var djiSelection: UUID?

    var onUpdate: ((ActionCameraDisplayState) -> Void)?
    private let dji = DJIActionCamera()
    private let insta360 = Insta360ActionCamera()
    private let defaults: UserDefaults
    private let clock = ContinuousClock()
    private var updatedAt: ContinuousClock.Instant?
    private var token: UInt32 = 0

    private static let brandKey = "MotoGPS.Camera.brand"
    private static let djiKey = "MotoGPS.Camera.DJI.identifier"

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        brand = defaults.string(forKey: Self.brandKey).flatMap(ActionCameraBrand.init(rawValue:))
        djiSelection = defaults.string(forKey: Self.djiKey).flatMap(UUID.init(uuidString:))
        dji.onUpdate = { [weak self] snapshot in self?.accept(snapshot, from: .dji) }
        insta360.onUpdate = { [weak self] snapshot in self?.accept(snapshot, from: .insta360) }
        dji.onScanning = { [weak self] active in self?.isScanning = active }
        dji.onDiscovery = { [weak self] cameras in self?.djiCandidates = cameras }
        dji.onPairingCode = { [weak self] code in self?.djiPairingCode = code }
    }

    func restore() {
        switch brand {
        case .dji:
            if let djiSelection { dji.connect(id: djiSelection) }
            else { accept(ActionCameraSnapshot(name: "DJI Osmo", phase: .disconnected), from: .dji) }
        case .insta360: insta360.connect()
        case nil: publish()
        }
    }

    func select(_ brand: ActionCameraBrand?) {
        guard self.brand != brand else { return }
        let previousBrand = self.brand
        self.brand = brand
        if previousBrand == .dji { dji.disconnect() }
        if previousBrand == .insta360 { insta360.disconnect() }
        djiPairingCode = nil
        defaults.set(brand?.rawValue, forKey: Self.brandKey)
        invalidateSession()
        snapshot = ActionCameraSnapshot(name: brand?.name ?? "", phase: .disconnected)
        restore()
    }

    func scanDJI() {
        guard brand == .dji else { return }
        dji.scan()
    }

    func retryConnection() {
        if brand == .dji {
            if let djiSelection { dji.connect(id: djiSelection) }
            else { scanDJI() }
        } else if brand == .insta360 {
            insta360.disconnect()
            insta360.connect()
        }
    }

    func connectDJI(_ candidate: DJICameraCandidate) {
        guard brand == .dji else { return }
        if djiSelection == candidate.id,
           snapshot.phase != .disconnected && snapshot.phase != .unavailable { return }
        djiSelection = candidate.id
        defaults.set(candidate.id.uuidString, forKey: Self.djiKey)
        invalidateSession()
        snapshot = ActionCameraSnapshot(name: candidate.name, phase: .connecting)
        publish()
        dji.connect(id: candidate.id)
    }

    @discardableResult
    func setRecording(_ recording: Bool, token commandToken: UInt32? = nil) -> Bool {
        guard let brand, token != 0, commandToken.map({ $0 == token }) ?? true,
              let updatedAt, updatedAt.duration(to: clock.now) < .seconds(5),
              snapshot.canSetRecording(recording) else { return false }
        switch brand {
        case .dji:
            return dji.setRecording(recording)
        case .insta360:
            insta360.setRecording(recording)
            return snapshot.phase == (recording ? .starting : .stopping)
        }
    }

    private func accept(_ state: ActionCameraSnapshot, from source: ActionCameraBrand) {
        guard brand == source else { return }
        let inactive = state.phase == .disconnected || state.phase == .unavailable || state.phase == .connecting
        let changedIdentity = state.name != snapshot.name
        let wasStale = updatedAt.map { $0.duration(to: clock.now) >= .seconds(5) } ?? true
        if (inactive && state.phase != snapshot.phase) || changedIdentity || wasStale || token == 0 {
            invalidateSession()
        }
        updatedAt = clock.now
        if state != snapshot { snapshot = state }
        publish()
    }

    private func invalidateSession() {
        token = brand == nil ? 0 : UInt32.random(in: 1 ... .max)
        updatedAt = nil
    }

    private func publish() {
        onUpdate?(ActionCameraDisplayState(brand: brand, snapshot: snapshot, token: token))
    }
}
