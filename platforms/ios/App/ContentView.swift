import SwiftUI

enum MotoScreen: Hashable {
    case routePreview
    case activeNavigation
}

enum MotoSheet: String, Identifiable {
    case device, settings, maps, gateway, camera
    var id: String { rawValue }
}

/// One primary flow — destination → route → ride — on a single stack.
/// Everything else (device, maps, settings) is a sheet over it.
struct ContentView: View {
    @ObservedObject var model: AppModel
    @State private var sheet: MotoSheet?

    var body: some View {
        NavigationStack(path: navigationPath) {
            HomeScreen(model: model, present: present)
                .navigationDestination(for: MotoScreen.self) { screen in
                    switch screen {
                    case .routePreview: RoutePreviewScreen(model: model, present: present)
                    case .activeNavigation: ActiveNavigationScreen(model: model, present: present)
                    }
                }
        }
        .tint(Moto.ink)
        .alert("使用高德演示导航？", isPresented: $model.showSDKConsent) {
            Button("同意并开始") { model.acceptSDKDemo() }
            Button("播放离线路线") { model.startReplayDemo() }
            Button("取消", role: .cancel) {}
        } message: {
            Text("高德会使用固定起终点和运行所需的设备信息。你可以在“隐私与数据”查看高德隐私政策。")
        }
        .alert("高德导航启动失败", isPresented: Binding(
            get: { model.amapFailure != nil },
            set: { if !$0 { model.amapFailure = nil } }
        )) {
            Button("确定", role: .cancel) {}
        } message: {
            Text(model.amapFailure ?? "")
        }
        .onChange(of: model.destinationQuery) { _, _ in model.destinationQueryDidChange() }
        .sheet(item: $sheet) { sheet in
            switch sheet {
            case .device:
                DeviceSheet(model: model)
            case .camera:
                NavigationStack {
                    ActionCameraSettingsView(camera: model.actionCamera, device: model.device)
                        .toolbar {
                            ToolbarItem(placement: .confirmationAction) {
                                Button("完成") { self.sheet = nil }
                                    .accessibilityIdentifier("camera-done")
                            }
                        }
                }
                .presentationDragIndicator(.visible)
            case .settings:
                SettingsSheet(model: model)
            case .maps:
                MapDownloadsView(
                    store: model.surroundingMap,
                    gatewayBaseURL: model.mapGatewayBaseURL,
                    route: model.mapDownloadRoute,
                    destinationName: model.selectedPlace?.name
                )
            case .gateway:
                GatewaySettingsView(model: model)
            }
        }
    }

    private func present(_ sheet: MotoSheet) {
        self.sheet = sheet
    }

    // Derive the stack from the session instead of synchronizing two mutable
    // paths with onChange. A system Back gesture uses the same cleanup as End.
    private var navigationPath: Binding<[MotoScreen]> {
        Binding(
            get: {
                if model.isNavigationActive { return [.activeNavigation] }
                if model.selectedPlace != nil { return [.routePreview] }
                return []
            },
            set: { path in
                if model.isNavigationActive, !path.contains(.activeNavigation) {
                    model.stopNavigation()
                } else if model.selectedPlace != nil, !path.contains(.routePreview) {
                    model.clearDestination()
                }
            }
        )
    }
}
