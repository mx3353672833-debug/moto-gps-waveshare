import SwiftUI

struct ActionCameraSettingsView: View {
    @ObservedObject var camera: ActionCameraController
    let device: BLEDeviceSnapshot
    @State private var choosingBrand = false
    @Environment(\.dynamicTypeSize) private var dynamicType

    var body: some View {
        List {
            if let brand = camera.brand, !choosingBrand {
                Section {
                    HStack(alignment: .center, spacing: 15) {
                        if let asset = matchingImage(for: camera.snapshot.name) {
                            Image(asset).resizable().scaledToFit().frame(width: 104, height: 92).accessibilityHidden(true)
                        }
                        VStack(alignment: .leading, spacing: 5) {
                            Text(brand.name)
                                .font(.caption.weight(.medium)).foregroundStyle(Moto.inkSecondary)
                            Text(camera.snapshot.name.isEmpty ? brand.name : camera.snapshot.name)
                                .font(.title3.bold())
                                .fixedSize(horizontal: false, vertical: true)
                            Text(connectionLabel)
                                .font(.subheadline).foregroundStyle(Moto.inkSecondary)
                        }
                        Spacer(minLength: 0)
                    }
                    .padding(.vertical, 5)
                    if let mode = camera.snapshot.mode { LabeledContent("拍摄模式", value: mode) }
                    if camera.snapshot.telemetryConnected || camera.snapshot.phase != .disconnected {
                        LabeledContent("录像状态", value: camera.snapshot.statusTitle)
                    }
                    if let elapsed = camera.snapshot.elapsedSeconds {
                        LabeledContent("录制时长", value: String(format: "%d:%02d", elapsed / 60, elapsed % 60))
                            .monospacedDigit()
                    }
                    if let battery = camera.snapshot.batteryPercent { LabeledContent("相机电量", value: "\(battery)%") }
                    if camera.snapshot.canSetRecording(true) && (brand != .dji || camera.snapshot.phase != .statusUnknown) {
                        Button("开始录像") { camera.setRecording(true) }
                    }
                    if camera.snapshot.canSetRecording(false) && (brand != .dji || camera.snapshot.phase != .statusUnknown) {
                        Button("停止录像", role: .destructive) { camera.setRecording(false) }
                    }
                }
                if brand == .dji { djiConnection }
                else {
                    Section {
                        if camera.snapshot.phase == .disconnected || camera.snapshot.phase == .unavailable {
                            Button("重新连接", action: camera.retryConnection)
                        }
                    } footer: {
                        Text("请在 iPhone 的 Wi-Fi 设置中加入相机热点，再返回 Glimpse。")
                    }
                }
                Section {
                    Button("更换相机") { choosingBrand = true }
                    Button("断开相机", role: .destructive) { camera.select(nil) }
                }
            } else {
                Section {
                    brandButton(.dji, asset: "OsmoAction4", model: "Osmo Action 4", transport: "蓝牙连接")
                } header: {
                    Text("选择相机品牌")
                }
                Section {
                    brandButton(.insta360, asset: "Insta360X4", model: "Insta360 X4", transport: "相机 Wi-Fi")
                }
                if choosingBrand && camera.brand != nil {
                    Button("返回当前相机") { choosingBrand = false }
                }
            }
            if case .connected = device.connection, !device.supportsActionCamera {
                Section { Text("更新圆屏固件后，可在圆屏上控制相机。").foregroundStyle(Moto.inkSecondary) }
            }
        }
        .listStyle(.insetGrouped)
        .motoCanvas()
        .navigationTitle("运动相机")
        .navigationBarTitleDisplayMode(.inline)
        .accessibilityIdentifier("camera-settings")
    }

    private var connectionLabel: String {
        let state = camera.snapshot
        if state.telemetryConnected { return "已连接" }
        switch state.phase {
        case .disconnected: return "未连接"
        case .connecting: return "正在连接"
        case .unavailable: return "未连接到相机"
        default: return "已连接"
        }
    }

    private func brandButton(_ brand: ActionCameraBrand, asset: String, model: String, transport: String) -> some View {
        let layout = dynamicType.isAccessibilitySize
            ? AnyLayout(VStackLayout(alignment: .leading, spacing: 12))
            : AnyLayout(HStackLayout(alignment: .center, spacing: 18))
        return Button {
            camera.select(brand)
            if brand == .dji { camera.scanDJI() }
            choosingBrand = false
        } label: {
            layout {
                Image(asset)
                    .resizable()
                    .scaledToFit()
                    .frame(maxWidth: dynamicType.isAccessibilitySize ? .infinity : 128)
                    .frame(height: 126)
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 6) {
                    Text(brand.name)
                        .font(.title3.weight(.bold))
                        .foregroundStyle(Moto.ink)
                    Text(model)
                        .font(.subheadline)
                        .foregroundStyle(Moto.inkSecondary)
                    HStack(spacing: 4) {
                        Text(transport)
                        Image(systemName: "chevron.right")
                            .font(.caption2.weight(.semibold))
                            .accessibilityHidden(true)
                    }
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(Moto.ink)
                    .padding(.top, 5)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .fixedSize(horizontal: false, vertical: true)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(MotoPressableStyle())
        .listRowInsets(EdgeInsets(top: 18, leading: 18, bottom: 18, trailing: 18))
        .accessibilityLabel("连接 \(brand.name) 相机")
        .accessibilityValue(transport)
        .accessibilityIdentifier("camera-brand-\(brand.rawValue)")
    }

    private func matchingImage(for name: String) -> String? {
        let normalized = name.lowercased().filter { $0.isLetter || $0.isNumber }
        if normalized == "osmoaction4" || normalized == "djiosmoaction4" { return "OsmoAction4" }
        if normalized == "insta360x4" { return "Insta360X4" }
        return nil
    }

    private var djiConnection: some View {
        Section {
            if let code = camera.djiPairingCode {
                LabeledContent("在相机上确认配对码", value: code).monospacedDigit()
            }
            if camera.djiSelection != nil && camera.snapshot.phase == .unavailable && !camera.snapshot.telemetryConnected {
                Button("重新连接", action: camera.retryConnection)
            }
            Button(action: camera.scanDJI) {
                HStack {
                    Text(camera.isScanning ? "正在搜索附近相机" : "搜索附近的 DJI 相机")
                    if camera.isScanning { Spacer(); ProgressView() }
                }
            }
            .disabled(camera.isScanning)
            ForEach(camera.djiCandidates) { candidate in
                Button { camera.connectDJI(candidate) } label: {
                    HStack {
                        Text(candidate.name)
                        Spacer()
                        if candidate.id == camera.djiSelection {
                            Image(systemName: "checkmark").accessibilityLabel("已选择")
                        }
                    }
                }
            }
        } footer: {
            if !camera.snapshot.telemetryConnected {
                Text("保持相机开机，在列表中选择相机。首次连接需在相机上确认配对。")
            }
        }
    }
}

struct CameraRecordingIndicator: View {
    @ObservedObject var camera: ActionCameraController

    var body: some View {
        if camera.snapshot.confirmedRecording {
            HStack(spacing: 6) {
                Circle().fill(Moto.critical).frame(width: 7, height: 7)
                Text("正在录制").font(.caption.weight(.semibold))
            }
            .foregroundStyle(Moto.ink)
            .accessibilityElement(children: .ignore)
            .accessibilityLabel("运动相机正在录制")
        }
    }
}
