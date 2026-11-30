import SwiftUI

/// "My display" as a sheet from home or the ride screen.
struct DeviceSheet: View {
    @ObservedObject var model: AppModel
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            DeviceDetailView(model: model)
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button("完成") { dismiss() }
                            .fontWeight(.semibold)
                            .accessibilityIdentifier("device-details-done")
                    }
                }
        }
        .presentationDetents([.large])
        .presentationDragIndicator(.visible)
        .presentationBackground(Moto.canvas)
    }
}

/// The display: live model, connection control, and its own settings.
struct DeviceDetailView: View {
    @ObservedObject var model: AppModel

    var body: some View {
        List {
            Section {
                DeviceStage(face: RoundFace.current(for: model))
                    .frame(height: 210)
            }
            .listRowBackground(Color.clear)
            .listRowInsets(EdgeInsets())

            Section {
                VStack(alignment: .leading, spacing: 10) {
                    HStack(alignment: .center, spacing: 8) {
                        StatusLamp(color: model.deviceStatusColor, isLive: model.deviceIsBusy)
                        Text(model.deviceStatusText)
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(Moto.inkSecondary)
                    }
                    Text(model.deviceName)
                        .font(.largeTitle.weight(.bold))
                        .foregroundStyle(Moto.ink)
                        .fixedSize(horizontal: false, vertical: true)
                    Text(model.deviceDetailText)
                        .font(.body)
                        .foregroundStyle(Moto.inkSecondary)
                        .fixedSize(horizontal: false, vertical: true)
                        .padding(.bottom, 6)
                    connectionButton
                }
                .padding(.vertical, 6)
            }

            Section {
                NavigationLink {
                    DisplayPagesView(model: model)
                } label: {
                    settingsLabel("圆屏页面", systemImage: "square.stack", value: visiblePagesSummary)
                }
                .accessibilityIdentifier("display-page-settings")
                NavigationLink {
                    ActionCameraSettingsView(camera: model.actionCamera, device: model.device)
                } label: {
                    settingsLabel("运动相机", systemImage: "camera")
                }
                .accessibilityIdentifier("action-camera-settings")
            } header: {
                Text("圆屏设置")
            }

            if model.deviceReady {
                Section("连接信息") {
                    LabeledContent("蓝牙协议", value: model.device.negotiatedProtocol)
                }
            }
        }
        .listStyle(.insetGrouped)
        .motoCanvas()
        .navigationTitle("我的圆屏")
        .navigationBarTitleDisplayMode(.inline)
        .accessibilityIdentifier("device-details-sheet")
    }

    private var connectionButton: some View {
        Group {
            switch model.device.connection {
            case .idle, .failed, .bluetoothUnavailable:
                Button(model.connectionActionTitle) {
                    if model.needsBluetoothPermission {
                        openSystemSettings()
                    } else {
                        model.toggleDeviceConnection()
                    }
                }
                .buttonStyle(MotoPrimaryButtonStyle())
            case .connected, .connecting, .scanning:
                Button(model.connectionActionTitle, action: model.toggleDeviceConnection)
                    .buttonStyle(MotoSecondaryButtonStyle())
            }
        }
        .accessibilityIdentifier("device-connection-action")
    }

    private var visiblePagesSummary: String {
        let visible = model.displayPages.order.filter { !model.displayPages.hidden.contains($0) }
        return "\(visible.count + 1) 页"
    }
}

/// Order and visibility of the round display's pages.
struct DisplayPagesView: View {
    @ObservedObject var model: AppModel

    var body: some View {
        List {
            Section {
                VStack(alignment: .leading, spacing: 8) {
                    LabeledContent("圆屏亮度", value: "\(model.displayBrightness)%")
                    Slider(value: Binding(
                        get: { Double(model.displayBrightness) },
                        set: { model.setDisplayBrightness(Int($0.rounded())) }
                    ), in: 1...100, step: 1)
                    .tint(Moto.ink)
                    .accessibilityLabel("圆屏亮度")
                    .accessibilityValue("\(model.displayBrightness)%")
                }
            } footer: {
                if !model.deviceReady {
                    Text("连接圆屏后自动应用。")
                } else if !model.device.supportsDisplaySettings {
                    Text("更新圆屏固件后可调节亮度和运动相机页面。")
                }
            }

            Section {
                pageStrip
                    .listRowBackground(Color.clear)
                    .listRowInsets(EdgeInsets(top: 4, leading: 0, bottom: 4, trailing: 0))
            }

            Section {
                HStack(spacing: 14) {
                    MotoRowIcon(systemImage: "location.north.fill")
                    Text("导航")
                    Spacer()
                    Text("固定第 1 页").foregroundStyle(Moto.inkSecondary)
                }
                .moveDisabled(true)
                ForEach(model.displayPages.order) { page in
                    HStack(spacing: 14) {
                        MotoRowIcon(systemImage: page.symbol)
                        Toggle(page.title, isOn: Binding(
                            get: { !model.displayPages.hidden.contains(page) },
                            set: { model.setDisplayPage(page, visible: $0) }
                        ))
                        .tint(Moto.positive)
                    }
                    .accessibilityAction(named: "上移\(page.title)") { model.moveDisplayPage(page, by: -1) }
                    .accessibilityAction(named: "下移\(page.title)") { model.moveDisplayPage(page, by: 1) }
                }
                .onMove(perform: model.reorderDisplayPages)
            } header: {
                Text("拖动调整顺序")
            } footer: {
                Text("从上到下，对应圆屏从左到右滑动的顺序。关闭的页面会被跳过。")
            }

            if !model.deviceReady {
                Section { Text("连接圆屏后自动同步。").foregroundStyle(Moto.inkSecondary) }
            } else if !model.device.supportsDisplayPageOrder {
                Section { Text("请更新圆屏固件以同步页面设置。").foregroundStyle(Moto.inkSecondary) }
            }
        }
        .listStyle(.insetGrouped)
        .environment(\.editMode, .constant(.active))
        .motoCanvas()
        .navigationTitle("圆屏页面")
        .navigationBarTitleDisplayMode(.inline)
    }

    /// A miniature of the swipe order on the display.
    private var pageStrip: some View {
        let visible = model.displayPages.order.filter { !model.displayPages.hidden.contains($0) }
        let symbols = ["location.north.fill"] + visible.map(\.symbol)
        return HStack(spacing: 0) {
            ForEach(Array(symbols.enumerated()), id: \.offset) { index, symbol in
                if index > 0 {
                    Image(systemName: "chevron.compact.right")
                        .font(.caption.weight(.bold))
                        .foregroundStyle(Moto.inkTertiary)
                        .frame(width: 12)
                }
                Image(systemName: symbol)
                    .font(.system(size: 17, weight: .semibold))
                    .foregroundStyle(Color(white: 0.95))
                    .frame(width: 42, height: 42)
                    .background(Circle().fill(Color(white: 0.04)))
                    .overlay(Circle().strokeBorder(Color(white: 0.7).opacity(0.6), lineWidth: 2))
            }
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, 8)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("圆屏页面顺序")
        .accessibilityValue((["导航"] + visible.map(\.title)).joined(separator: "，"))
    }
}

extension RoundDisplayPage {
    var symbol: String {
        switch self {
        case .speed: return "gauge.with.dots.needle.67percent"
        case .compass: return "safari"
        case .music: return "music.note"
        case .camera: return "video"
        }
    }
}

func settingsLabel(_ title: String, systemImage: String, value: String? = nil) -> some View {
    HStack(spacing: 14) {
        MotoRowIcon(systemImage: systemImage)
        Text(title).foregroundStyle(Moto.ink)
        Spacer(minLength: 8)
        if let value {
            Text(value)
                .foregroundStyle(Moto.inkSecondary)
                .lineLimit(1)
        }
    }
}
