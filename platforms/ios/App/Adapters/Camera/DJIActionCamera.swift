@preconcurrency import CoreBluetooth
import Foundation

struct DJICameraCandidate: Identifiable, Equatable {
    let id: UUID
    let name: String
}

// DJI Osmo R SDK, published in DJI's Osmo-GPS-Controller-Demo documentation.
struct DJIActionPacket: Equatable {
    static let pairing: UInt8 = 0x19
    static let cameraStatus: UInt8 = 0x02
    static let recording: UInt8 = 0x03
    static let subscribe: UInt8 = 0x05
    static let controllerID: [UInt8] = [1, 0, 0, 0]
    private static let minimumLength = 18

    let set: UInt8
    let command: UInt8
    let kind: UInt8
    let sequence: UInt16
    let data: [UInt8]
    var isResponse: Bool { kind & 0x20 != 0 }

    var bytes: [UInt8] {
        let length = UInt16(Self.minimumLength + data.count)
        var frame: [UInt8] = [
            0xAA, UInt8(truncatingIfNeeded: length), UInt8(length >> 8), kind,
            0, 0, 0, 0, UInt8(truncatingIfNeeded: sequence), UInt8(sequence >> 8)
        ]
        let headerCRC = Self.checksum(frame, seed: UInt16(0x3AA3), polynomial: 0xA001)
        frame += [UInt8(truncatingIfNeeded: headerCRC), UInt8(headerCRC >> 8), set, command]
        frame += data
        let frameCRC = Self.checksum(frame, seed: UInt32(0x3AA3), polynomial: 0xEDB88320)
        frame += (0..<4).map { UInt8(truncatingIfNeeded: frameCRC >> ($0 * 8)) }
        return frame
    }

    static func pairingData(identity: [UInt8], code: UInt16, known: Bool) -> [UInt8] {
        var payload = controllerID + [16] + identity + [0, 0, 0, 0, 0, known ? 0 : 1]
        payload += [UInt8(truncatingIfNeeded: code), UInt8(code >> 8), 0, 0, 0, 0]
        return payload
    }

    static func recordingData(start: Bool, receiver: [UInt8]) -> [UInt8] {
        receiver + [start ? 0 : 1, 0, 0, 0, 0]
    }

    // CoreBluetooth notifications may hold a partial packet or multiple packets.
    static func read(from buffer: inout [UInt8]) -> Self? {
        while let sync = buffer.firstIndex(of: 0xAA) {
            buffer.removeFirst(sync)
            guard buffer.count >= 12 else { return nil }
            let length = Int(word(buffer, offset: 1) & 0x03FF)
            guard length >= minimumLength, buffer[4] == 0,
                  checksum(buffer.prefix(10), seed: UInt16(0x3AA3), polynomial: 0xA001) == word(buffer, offset: 10) else {
                buffer.removeFirst()
                continue
            }
            guard buffer.count >= length else { return nil }
            let trailer = length - 4
            let expected = UInt32(word(buffer, offset: trailer)) | UInt32(word(buffer, offset: trailer + 2)) << 16
            guard checksum(buffer.prefix(trailer), seed: UInt32(0x3AA3), polynomial: 0xEDB88320) == expected else {
                buffer.removeFirst()
                continue
            }
            let packet = Self(set: buffer[12], command: buffer[13], kind: buffer[3],
                              sequence: word(buffer, offset: 8), data: Array(buffer[14..<trailer]))
            buffer.removeFirst(length)
            return packet
        }
        buffer.removeAll(keepingCapacity: true)
        return nil
    }

    static func word(_ bytes: [UInt8], offset: Int) -> UInt16 {
        UInt16(bytes[offset]) | UInt16(bytes[offset + 1]) << 8
    }

    private static func checksum<T: FixedWidthInteger>(
        _ bytes: some Sequence<UInt8>, seed: T, polynomial: T
    ) -> T {
        var value = seed
        for byte in bytes {
            value ^= T(byte)
            for _ in 0..<8 {
                value = value & 1 == 0 ? value >> 1 : (value >> 1) ^ polynomial
            }
        }
        return value
    }
}

struct DJIActionTelemetry: Equatable {
    // DJI R SDK 1D02. Some firmware revisions end the push before the
    // optional fields at offsets 27...37. Read only fields actually present.
    private static let recordingModes: [UInt8: String] = [
        0x00: "慢动作", 0x01: "视频", 0x02: "延时摄影", 0x0A: "运动延时",
        0x28: "超级夜景", 0x34: "人物跟随", 0x38: "全景视频", 0x3A: "全景运动延时",
        0x3C: "自拍", 0x41: "增强视频", 0x43: "炫运模式", 0x44: "全景超级夜景", 0x4A: "单镜头超级夜景"
    ]

    let phase: ActionCameraPhase
    let mode: String
    let preRecording: Bool
    let restriction: String?
    let elapsedSeconds: UInt16?
    let batteryPercent: UInt8?

    init?(data: [UInt8]) {
        guard data.count >= 7 else { return nil }
        let state = data[1]
        let modeName = Self.recordingModes[data[0]]
        mode = modeName ?? [0x05: "拍照", 0x3F: "全景拍照", 0x1A: "直播", 0x23: "USB 直播"][data[0]] ?? "其他模式"
        batteryPercent = data.indices.contains(37) && data[37] <= 100 ? data[37] : nil
        preRecording = state == 5
        if modeName != nil && state == 3 {
            phase = .recording
            elapsedSeconds = DJIActionPacket.word(data, offset: 5)
            restriction = nil
            return
        }
        elapsedSeconds = nil
        if modeName == nil { restriction = "请在相机上切到录像模式" }
        else if data.indices.contains(30) && (2...3).contains(data[30]) { restriction = "相机温度过高" }
        else if data.indices.contains(28) && data[28] == 3 { restriction = "相机休眠中" }
        else if state == 2 { restriction = "请退出相机回放" }
        else if [0, 1, 5].contains(state) { restriction = nil }
        else { restriction = "等待相机就绪" }
        phase = restriction == nil ? .ready : .unavailable
    }
}

@MainActor
final class DJIActionCamera: NSObject {
    private static let service = CBUUID(string: "FFF0")
    private static let status = CBUUID(string: "FFF4")
    private static let control = CBUUID(string: "FFF5")
    private static let identityKey = "actionCamera.dji.remoteIdentity"
    private static let pairedKey = "actionCamera.dji.pairedIdentifiers"

    var onUpdate: ((ActionCameraSnapshot) -> Void)?
    var onScanning: ((Bool) -> Void)?
    var onDiscovery: (([DJICameraCandidate]) -> Void)?
    var onPairingCode: ((String?) -> Void)?

    private lazy var central = CBCentralManager(
        delegate: self, queue: nil, options: [CBCentralManagerOptionShowPowerAlertKey: false]
    )
    private let defaults = UserDefaults.standard
    // iOS hides the Bluetooth MAC. The camera also accepts a 16-byte remote
    // identifier, which lets it recognize the same phone across sessions.
    private lazy var remoteIdentity: [UInt8] = {
        if let data = defaults.data(forKey: Self.identityKey), data.count == 16 { return Array(data) }
        let uuid = UUID().uuid
        let identity = withUnsafeBytes(of: uuid) { Array($0) }
        defaults.set(Data(identity), forKey: Self.identityKey)
        return identity
    }()

    private var discovered: [UUID: (DJICameraCandidate, CBPeripheral)] = [:]
    private var selected: UUID?
    private var peripheral: CBPeripheral?
    private var retiring: CBPeripheral?
    private var control: CBCharacteristic?
    private var sequence: UInt16 = 0
    private var incoming: [UInt8] = []
    private var awaitingVerification = false
    private var verified = false
    private var lastTelemetry: DJIActionTelemetry?
    private var lastTelemetryAt: TimeInterval?
    private var pendingRecording: (desired: Bool, sequence: UInt16)?
    private var commandFailed = false
    private var bootstrapQueue: [DJIActionPacket] = []
    private var gattWrite: DJIActionPacket?
    private var modelName: String?
    private var receiverID: [UInt8]?
    private var userScan = false {
        didSet { if userScan != oldValue { onScanning?(userScan) } }
    }
    private var locatingSelection = false
    private var scanDeadline: Task<Void, Never>?
    private var connectionDeadline: Task<Void, Never>?
    private var retirementDeadline: Task<Void, Never>?
    private var retryTask: Task<Void, Never>?
    private var commandDeadline: Task<Void, Never>?
    private var statusWatchdog: Task<Void, Never>?

    func scan() {
        userScan = true
        discovered.removeAll(keepingCapacity: true)
        onDiscovery?([])
        if central.state == .poweredOn, central.isScanning { central.stopScan() }
        updateScanning()
        scanDeadline?.cancel()
        scanDeadline = Task { [weak self] in
            try? await Task.sleep(for: .seconds(15))
            guard !Task.isCancelled, let self else { return }
            self.userScan = false
            self.updateScanning()
        }
    }

    func connect(id: UUID) {
        guard selected != id || peripheral == nil else { return }
        selected = id
        userScan = false
        retryTask?.cancel()
        retryingID = nil
        retireLink()
        publish(.connecting)
        _ = central
        attemptConnection()
    }

    func disconnect() {
        selected = nil
        userScan = false
        locatingSelection = false
        retryTask?.cancel()
        if peripheral != nil || retiring != nil { retireLink() }
        updateScanning()
        publish(.disconnected)
    }

    @discardableResult
    func setRecording(_ recording: Bool) -> Bool {
        guard pendingRecording == nil, let receiverID, let lastTelemetry, let lastTelemetryAt,
              ProcessInfo.processInfo.systemUptime - lastTelemetryAt < 4,
              lastTelemetry.phase == (recording ? .ready : .recording) else { return false }

        commandFailed = false
        let request = packet(set: 0x1D, command: DJIActionPacket.recording, kind: 0x02,
                             data: DJIActionPacket.recordingData(start: recording, receiver: receiverID))
        guard bootstrapQueue.isEmpty, send(request) else {
            failCommand()
            return false
        }
        pendingRecording = (recording, request.sequence)
        publish(recording ? .starting : .stopping, telemetry: lastTelemetry)
        commandDeadline = Task { [weak self] in
            try? await Task.sleep(for: .seconds(5))
            guard !Task.isCancelled, let self, self.pendingRecording?.sequence == request.sequence else { return }
            self.failCommand()
        }
        return true
    }

    private var name: String {
        if let modelName { return modelName }
        if let selected, let candidate = discovered[selected]?.0 { return candidate.name }
        return peripheral?.name ?? "DJI Osmo"
    }

    private func publish(_ phase: ActionCameraPhase, telemetry: DJIActionTelemetry? = nil) {
        let snapshot = ActionCameraSnapshot(
            name: name, phase: phase, elapsedSeconds: telemetry?.elapsedSeconds,
            batteryPercent: telemetry?.batteryPercent, mode: telemetry?.mode,
            isPreRecording: telemetry?.preRecording ?? false, restriction: telemetry?.restriction,
            telemetryConnected: telemetry != nil || verified
        )
        onUpdate?(snapshot)
    }

    private func publishTelemetry(_ telemetry: DJIActionTelemetry) {
        if let pendingRecording {
            let expected: ActionCameraPhase = pendingRecording.desired ? .recording : .ready
            if telemetry.phase == expected {
                clearCommand()
            } else {
                publish(pendingRecording.desired ? .starting : .stopping, telemetry: telemetry)
                return
            }
        }
        let phase: ActionCameraPhase
        if commandFailed, telemetry.phase == .recording {
            phase = .recordingCommandFailed
        } else if commandFailed, telemetry.phase == .ready {
            phase = .commandFailed
        } else {
            phase = telemetry.phase
        }
        publish(phase, telemetry: telemetry)
    }

    private func clearCommand() {
        pendingRecording = nil
        commandDeadline?.cancel()
        commandDeadline = nil
        commandFailed = false
    }

    private func failCommand() {
        clearCommand()
        commandFailed = true
        if let lastTelemetry { publishTelemetry(lastTelemetry) }
    }

    private func updateScanning() {
        // Create the manager only for an explicit scan or a selected camera.
        guard userScan || locatingSelection || centralWasUsed else { return }
        guard central.state == .poweredOn else { return }
        if userScan || locatingSelection {
            for camera in central.retrieveConnectedPeripherals(withServices: [Self.service]) {
                captureCandidate(camera, name: camera.name ?? "DJI Osmo")
            }
            if !central.isScanning { central.scanForPeripherals(withServices: nil) }
        } else if central.isScanning {
            central.stopScan()
        }
    }

    private var centralWasUsed = false

    private func attemptConnection() {
        guard let selected, peripheral == nil, retiring == nil else { return }
        guard central.state == .poweredOn else {
            if central.state != .unknown && central.state != .resetting { publish(.unavailable) }
            return
        }
        retryTask?.cancel()
        publish(.connecting)
        let known = discovered[selected]?.1 ?? central.retrievePeripherals(withIdentifiers: [selected]).first
        locatingSelection = known == nil
        updateScanning()
        connectionDeadline?.cancel()
        connectionDeadline = Task { [weak self] in
            try? await Task.sleep(for: .seconds(35))
            guard !Task.isCancelled, let self, self.selected == selected else { return }
            self.linkFailed()
        }
        if let known { attach(known) }
    }

    private func attach(_ target: CBPeripheral) {
        guard peripheral == nil, retiring == nil else { return }
        peripheral = target
        locatingSelection = false
        updateScanning()
        target.delegate = self
        if target.state == .connected {
            target.discoverServices([Self.service])
        } else {
            central.connect(target)
        }
    }

    private func resetLink() {
        locatingSelection = false
        connectionDeadline?.cancel()
        statusWatchdog?.cancel()
        clearCommand()
        lastTelemetry = nil
        lastTelemetryAt = nil
        incoming.removeAll(keepingCapacity: true)
        bootstrapQueue.removeAll()
        gattWrite = nil
        control = nil
        awaitingVerification = false
        verified = false
        receiverID = nil
        modelName = nil
        onPairingCode?(nil)
    }

    private func retireLink() {
        resetLink()
        guard let target = peripheral else { return }
        peripheral = nil
        target.delegate = nil
        guard target.state != .disconnected else { return }
        retiring = target
        central.cancelPeripheralConnection(target)
        retirementDeadline?.cancel()
        retirementDeadline = Task { [weak self] in
            try? await Task.sleep(for: .seconds(2))
            guard !Task.isCancelled, let self, self.retiring?.identifier == target.identifier else { return }
            self.finishRetirement()
        }
    }

    private func finishRetirement() {
        retirementDeadline?.cancel()
        retiring = nil
        if let selected, selected != retryingID { attemptConnection() }
    }

    private var retryingID: UUID?

    private func linkFailed(retry: Bool = true) {
        retryTask?.cancel()
        retryingID = selected
        retireLink()
        updateScanning()
        publish(.unavailable)
        guard retry, let selected, isRemembered(selected), central.state == .poweredOn else { return }
        retryTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(8))
            guard !Task.isCancelled, let self, self.selected == selected else { return }
            self.retryingID = nil
            self.attemptConnection()
        }
    }

    private func isRemembered(_ id: UUID) -> Bool {
        defaults.stringArray(forKey: Self.pairedKey)?.contains(id.uuidString) == true
    }

    private func remember(_ id: UUID) {
        guard !isRemembered(id) else { return }
        defaults.set((defaults.stringArray(forKey: Self.pairedKey) ?? []) + [id.uuidString], forKey: Self.pairedKey)
    }

    private func packet(set: UInt8, command: UInt8, kind: UInt8, data: [UInt8]) -> DJIActionPacket {
        sequence &+= 1
        return DJIActionPacket(set: set, command: command, kind: kind, sequence: sequence, data: data)
    }

    @discardableResult
    private func send(_ packet: DJIActionPacket) -> Bool {
        guard let peripheral, peripheral.state == .connected, let control, gattWrite == nil else { return false }
        let bytes = Data(packet.bytes)
        if control.properties.contains(.writeWithoutResponse) {
            guard bytes.count <= peripheral.maximumWriteValueLength(for: .withoutResponse),
                  peripheral.canSendWriteWithoutResponse else { return false }
            peripheral.writeValue(bytes, for: control, type: .withoutResponse)
        } else {
            guard control.properties.contains(.write),
                  bytes.count <= peripheral.maximumWriteValueLength(for: .withResponse) else { return false }
            gattWrite = packet
            peripheral.writeValue(bytes, for: control, type: .withResponse)
        }
        return true
    }

    private func enqueue(_ packet: DJIActionPacket) {
        bootstrapQueue.append(packet)
        drainWrites()
    }

    private func drainWrites() {
        while let next = bootstrapQueue.first, send(next) {
            bootstrapQueue.removeFirst()
        }
    }

    private func subscribeToStatus() {
        // Push 2 Hz and whenever the camera changes state.
        let request = packet(set: 0x1D, command: DJIActionPacket.subscribe, kind: 0,
                             data: [3, 20, 0, 0, 0, 0])
        enqueue(request)
    }

    private func receive(_ packet: DJIActionPacket, from target: CBPeripheral) {
        if packet.set == 0, packet.command == DJIActionPacket.pairing, awaitingVerification {
            if packet.isResponse {
                if packet.data.indices.contains(4), packet.data[4] != 0 { linkFailed(retry: false) }
                return
            }
            // Some firmware omits the reserved connection-index byte.
            guard let verification = [26, 25].first(where: {
                packet.data.indices.contains($0 + 3) && packet.data[$0] == 2
            }) else { return }
            guard DJIActionPacket.word(packet.data, offset: verification + 1) == 0 else {
                linkFailed(retry: false)
                return
            }
            let id = Array(packet.data.prefix(4))
            receiverID = id
            let models: [UInt8: String] = [0x33: "Osmo Action 4", 0x44: "Osmo Action 5 Pro", 0x55: "Osmo Action 6", 0x66: "Osmo 360"]
            modelName = zip(id, id.dropFirst()).compactMap { a, b in
                a == 0xFF ? models[b] : (b == 0xFF ? models[a] : nil)
            }.first
            awaitingVerification = false
            verified = true
            publish(.statusUnknown)
            onPairingCode?(nil)
            // A single connected camera receives index zero.
            let response = DJIActionPacket.controllerID + [0, 0, 0, 0, 0]
            let acknowledgment = DJIActionPacket(set: 0, command: DJIActionPacket.pairing, kind: 0x20,
                                                 sequence: packet.sequence, data: response)
            enqueue(acknowledgment)
            subscribeToStatus()
            return
        }
        guard verified, packet.set == 0x1D else { return }
        if packet.command == DJIActionPacket.recording, packet.isResponse, packet.sequence == pendingRecording?.sequence,
           let status = packet.data.first, status != 0 {
            failCommand()
        }
        guard packet.command == DJIActionPacket.cameraStatus, !packet.isResponse,
              let telemetry = DJIActionTelemetry(data: packet.data) else { return }
        #if DEBUG
        if lastTelemetry?.phase != telemetry.phase ||
            lastTelemetry?.preRecording != telemetry.preRecording || lastTelemetry?.mode != telemetry.mode {
            let flags = [28, 29, 30].map { packet.data.indices.contains($0) ? String(packet.data[$0]) : "–" }.joined(separator: "/")
            print("[Glimpse.Camera] model=\(modelName ?? "DJI") bytes=\(packet.data.count) mode=\(packet.data[0]) status=\(packet.data[1]) power/next/temp=\(flags) phase=\(telemetry.phase) pre=\(telemetry.preRecording)")
        }
        #endif
        if lastTelemetryAt == nil {
            remember(target.identifier)
            connectionDeadline?.cancel()
            monitorStatus()
        }
        if commandFailed, lastTelemetry?.phase != telemetry.phase { commandFailed = false }
        lastTelemetryAt = ProcessInfo.processInfo.systemUptime
        lastTelemetry = telemetry
        publishTelemetry(telemetry)
    }

    private func monitorStatus() {
        statusWatchdog?.cancel()
        statusWatchdog = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(2))
                guard !Task.isCancelled, let self, let last = self.lastTelemetryAt else { return }
                let silence = ProcessInfo.processInfo.systemUptime - last
                if silence >= 10 {
                    self.linkFailed()
                    return
                }
                if silence >= 4 {
                    self.clearCommand()
                    self.publish(.statusUnknown)
                    if self.bootstrapQueue.isEmpty { self.subscribeToStatus() }
                }
            }
        }
    }
}

extension DJIActionCamera: @preconcurrency CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        centralWasUsed = true
        if central.state == .poweredOn {
            retryingID = nil
            updateScanning()
            attemptConnection()
        } else if central.state != .unknown {
            retryTask?.cancel()
            retirementDeadline?.cancel()
            peripheral = nil
            retiring = nil
            resetLink()
            if selected != nil { publish(.unavailable) }
        }
    }

    func centralManager(
        _ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
        advertisementData: [String: Any], rssi RSSI: NSNumber
    ) {
        guard let manufacturer = advertisementData[CBAdvertisementDataManufacturerDataKey] as? Data else { return }
        let bytes = Array(manufacturer)
        guard bytes.count >= 5, bytes[0] == 0xAA, bytes[1] == 0x08, bytes[4] == 0xFA else { return }
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? peripheral.name ??
            "DJI Osmo \(peripheral.identifier.uuidString.suffix(4))"

        captureCandidate(peripheral, name: name)
    }

    private func captureCandidate(_ peripheral: CBPeripheral, name: String) {
        let candidate = DJICameraCandidate(id: peripheral.identifier, name: name)
        if discovered[candidate.id]?.0 != candidate {
            discovered[candidate.id] = (candidate, peripheral)
            onDiscovery?(discovered.values.map { $0.0 }.sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending })
        }
        if locatingSelection, selected == candidate.id { attach(peripheral) }
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard self.peripheral === peripheral else { return }
        peripheral.discoverServices([Self.service])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        connectionEnded(peripheral)
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        connectionEnded(peripheral)
    }

    private func connectionEnded(_ target: CBPeripheral) {
        if retiring === target {
            finishRetirement()
        } else if peripheral === target {
            peripheral = nil
            linkFailed()
        }
    }
}

extension DJIActionCamera: @preconcurrency CBPeripheralDelegate {
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard self.peripheral === peripheral else { return }
        guard error == nil, let service = peripheral.services?.first(where: { $0.uuid == Self.service }) else {
            linkFailed(retry: false)
            return
        }
        peripheral.discoverCharacteristics([Self.status, Self.control], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard self.peripheral === peripheral, service.uuid == Self.service else { return }
        guard error == nil, let status = service.characteristics?.first(where: { $0.uuid == Self.status }),
              let control = service.characteristics?.first(where: { $0.uuid == Self.control }) else {
            linkFailed(retry: false)
            return
        }
        self.control = control
        peripheral.setNotifyValue(true, for: status)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral, characteristic.uuid == Self.status else { return }
        guard error == nil, characteristic.isNotifying else {
            linkFailed()
            return
        }
        guard !awaitingVerification, !verified else { return }
        awaitingVerification = true
        let code = UInt16.random(in: 1000...9999)
        onPairingCode?(String(code))
        let pairing = packet(set: 0, command: DJIActionPacket.pairing, kind: 0x02,
                             data: DJIActionPacket.pairingData(identity: remoteIdentity, code: code,
                                                              known: isRemembered(peripheral.identifier)))
        enqueue(pairing)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral, characteristic.uuid == Self.status, error == nil,
              let value = characteristic.value else { return }
        incoming.append(contentsOf: value)
        while let packet = DJIActionPacket.read(from: &incoming) {
            receive(packet, from: peripheral)
        }
    }

    func peripheralIsReady(toSendWriteWithoutResponse peripheral: CBPeripheral) {
        guard self.peripheral === peripheral else { return }
        drainWrites()
    }

    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard self.peripheral === peripheral, characteristic.uuid == Self.control, let write = gattWrite else { return }
        gattWrite = nil
        if error != nil {
            if write.command == DJIActionPacket.recording, write.set == 0x1D {
                if pendingRecording?.sequence == write.sequence { failCommand() }
            } else {
                linkFailed()
                return
            }
        }
        drainWrites()
    }
}
