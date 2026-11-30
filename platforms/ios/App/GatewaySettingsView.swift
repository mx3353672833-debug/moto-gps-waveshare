import MotoNavigationCore
import SwiftUI

/// Gateway setup presented as its own sheet (first-run card on home).
struct GatewaySettingsView: View {
    @ObservedObject var model: AppModel
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            GatewaySettingsForm(model: model)
                .toolbar {
                    ToolbarItem(placement: .cancellationAction) {
                        Button("取消") { dismiss() }.disabled(model.isUpdatingGateway)
                    }
                }
        }
        .presentationBackground(Moto.canvas)
        .interactiveDismissDisabled(model.isUpdatingGateway)
    }
}

/// The form itself; pushed from Settings or embedded in the sheet above.
/// Saving dismisses whichever container it is in.
struct GatewaySettingsForm: View {
    @ObservedObject var model: AppModel
    @Environment(\.dismiss) private var dismiss
    @State private var address = ""
    @State private var message: String?
    @State private var messageIsPositive = false
    @State private var isChecking = false
    @State private var checkTask: Task<Void, Never>?

    var body: some View {
        Form {
            Section {
                VStack(alignment: .leading, spacing: 10) {
                    MotoRowIcon(systemImage: "point.3.connected.trianglepath.dotted")
                    Text("导航网关")
                        .font(.title3.weight(.bold))
                        .foregroundStyle(Moto.ink)
                    Text("地点搜索、路线规划和在线地图都经过你自己部署的网关。高德 Key 只保存在网关上，不进入 App。")
                        .font(.subheadline)
                        .foregroundStyle(Moto.inkSecondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .padding(.vertical, 4)
            }
            .listRowBackground(Color.clear)
            .listRowInsets(EdgeInsets(top: 0, leading: 4, bottom: 0, trailing: 4))

            Section {
                TextField("https://你的网关地址/", text: $address, axis: .vertical)
                    .keyboardType(.URL)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .font(.body.monospaced())
                    .accessibilityIdentifier("gateway-address-field")
                    .disabled(model.isUpdatingGateway)
            } header: {
                Text("网关地址")
            } footer: {
                Text("填写完整的 HTTPS 根地址，例如 https://nav.example.com/moto-gps/api/。")
            }

            Section {
                Button {
                    checkConnection()
                } label: {
                    HStack {
                        Label("测试连接", systemImage: "antenna.radiowaves.left.and.right")
                        if isChecking { Spacer(); ProgressView() }
                    }
                }
                .disabled(isChecking || model.isUpdatingGateway || address.isEmpty)
                .accessibilityIdentifier("gateway-check-button")
                if let message {
                    Label {
                        Text(message)
                            .accessibilityIdentifier("gateway-status-message")
                    } icon: {
                        Image(systemName: messageIsPositive ? "checkmark.circle.fill" : "exclamationmark.circle.fill")
                            .foregroundStyle(messageIsPositive ? Moto.positive : Moto.caution)
                    }
                    .font(.subheadline)
                    .foregroundStyle(Moto.inkSecondary)
                }
            } footer: {
                Text("连接测试只检查网关状态；真实搜索、导航和地图还需要相应服务可用。")
            }

            Section {
                Label("保存后立即生效。更换地址会清空当前搜索并暂停地图下载，已下载的地图仍会保留。", systemImage: "arrow.triangle.2.circlepath")
                Label("地点、路线和定位请求会发送到这个地址，请使用你信任的网关。", systemImage: "lock.shield")
                if model.isNavigationActive {
                    Label("请先结束导航，再更换网关地址。", systemImage: "exclamationmark.triangle")
                        .foregroundStyle(Moto.caution)
                }
            }
            .font(.footnote)
            .foregroundStyle(Moto.inkSecondary)
        }
        .motoCanvas()
        .navigationTitle("导航网关")
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .confirmationAction) {
                Button("保存") {
                    checkTask?.cancel()
                    isChecking = false
                    Task {
                        do {
                            try await model.saveGatewayAddress(address)
                            dismiss()
                        } catch {
                            messageIsPositive = false
                            message = error.localizedDescription
                        }
                    }
                }
                .fontWeight(.semibold)
                .disabled(model.isNavigationActive || model.isUpdatingGateway || address.isEmpty)
                .accessibilityIdentifier("gateway-save-button")
            }
        }
        .onAppear { address = model.isGatewayConfigured ? model.mapGatewayBaseURL.absoluteString : "" }
        .onChange(of: address) { _, _ in
            checkTask?.cancel()
            isChecking = false
            message = nil
        }
        .onDisappear { checkTask?.cancel() }
    }

    private func checkConnection() {
        checkTask?.cancel()
        message = nil
        let url: URL
        do { url = try GatewayConfiguration.normalizedURL(address) }
        catch {
            messageIsPositive = false
            message = error.localizedDescription
            return
        }
        isChecking = true
        checkTask = Task { @MainActor in
            defer { if !Task.isCancelled { isChecking = false } }
            do {
                var request = URLRequest(url: url.appendingPathComponent("healthz"))
                request.timeoutInterval = 10
                request.cachePolicy = .reloadIgnoringLocalCacheData
                let (bytes, response) = try await URLSession.shared.bytes(for: request)
                defer { bytes.task.cancel() }
                guard let response = response as? HTTPURLResponse, response.statusCode == 200,
                      response.expectedContentLength <= 65_536 else { throw URLError(.badServerResponse) }
                var data = Data()
                for try await byte in bytes {
                    guard data.count < 65_536 else { throw URLError(.dataLengthExceedsMaximum) }
                    data.append(byte)
                }
                struct Health: Decodable {
                    let status: String
                    let ready_for_live_navigation: Bool
                }
                let health = try JSONDecoder().decode(Health.self, from: data)
                guard health.status == "ok" else { throw URLError(.badServerResponse) }
                try Task.checkCancellation()
                messageIsPositive = health.ready_for_live_navigation
                message = health.ready_for_live_navigation
                    ? "网关已连接，已启用实时导航配置。"
                    : "网关已连接，但尚未启用实时导航。请检查服务端配置。"
            } catch {
                guard !Task.isCancelled else { return }
                messageIsPositive = false
                message = "连接失败，请检查地址、HTTPS 证书和网关是否已启动。"
            }
        }
    }
}
