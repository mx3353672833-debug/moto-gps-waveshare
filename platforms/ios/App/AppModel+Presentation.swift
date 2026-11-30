import CoreBluetooth
import SwiftUI
import UIKit

/// User-facing wording and status colours derived from `AppModel`, shared by
/// every screen so the same state always reads the same way.
extension AppModel {
    var deviceStatusText: String {
        switch device.connection {
        case .connected: return deviceReady ? "已连接" : "正在准备"
        case .scanning: return "正在搜索圆屏"
        case .connecting: return "正在连接"
        case .failed: return "等待重连"
        case .bluetoothUnavailable: return "蓝牙不可用"
        case .idle: return "未连接"
        }
    }

    var deviceStatusColor: Color {
        switch device.connection {
        case .connected: return deviceReady ? Moto.positive : Moto.caution
        case .scanning, .connecting: return Moto.caution
        case .failed, .bluetoothUnavailable: return Moto.critical
        case .idle: return Moto.inkTertiary
        }
    }

    var deviceIsBusy: Bool {
        switch device.connection {
        case .scanning, .connecting: return true
        case .connected: return !deviceReady
        default: return false
        }
    }

    var deviceName: String {
        switch device.connection {
        case let .connected(name), let .connecting(name):
            // Older firmware still advertises the original product name.
            return name.caseInsensitiveCompare("MOTO GPS") == .orderedSame ? "Glimpse" : name
        default: return "Glimpse"
        }
    }

    var needsBluetoothPermission: Bool {
        if case .bluetoothUnavailable = device.connection {
            return CBManager.authorization == .denied
        }
        return false
    }

    var deviceDetailText: String {
        switch device.connection {
        case .connected:
            if !deviceReady { return "正在准备同步导航。" }
            return isNavigationActive ? "骑行中，圆屏会随导航更新。" : "开始导航后，转向和距离会显示在圆屏上。"
        case .failed:
            return "请确认圆屏已开机并靠近 iPhone。Glimpse 会自动重试。"
        case .bluetoothUnavailable:
            if needsBluetoothPermission { return "请在系统设置中允许 Glimpse 使用蓝牙。" }
            if CBManager.authorization == .restricted { return "iPhone 已限制蓝牙权限。请检查设备的使用限制。" }
            return "请在 iPhone 上开启蓝牙，Glimpse 会继续搜索圆屏。"
        case .scanning:
            return "请打开圆屏电源并靠近 iPhone。找到圆屏后会自动连接。"
        case .connecting:
            return "请让圆屏保持开机，正在建立导航连接。"
        case .idle:
            return "打开圆屏电源，将它放在 iPhone 附近。"
        }
    }

    var connectionActionTitle: String {
        switch device.connection {
        case .connected: return "断开连接"
        case .scanning: return "停止搜索"
        case .connecting: return "取消连接"
        case .failed: return "重新连接"
        case .idle: return "连接圆屏"
        case .bluetoothUnavailable: return needsBluetoothPermission ? "打开 App 设置" : "重新检查蓝牙"
        }
    }

    var searchLocationStatusText: String {
        switch searchLocationStatus {
        case .available: return "已获取"
        case .preparing: return "获取中"
        case .permissionDenied: return "未获授权"
        case .unavailable: return "暂不可用"
        }
    }

    var gatewayDisplayName: String {
        isGatewayConfigured ? (mapGatewayBaseURL.host() ?? mapGatewayBaseURL.absoluteString) : "未设置"
    }

    // MARK: Ride

    var rideTitle: String {
        if navigationFailure != nil { return "导航需要处理" }
        switch navigation.stateName {
        case "acquiring": return "正在获取位置"
        case "planning": return "正在规划路线"
        case "rerouting": return "正在重新规划"
        case "arrived": return "已到达目的地"
        case "navigating": return isDemoActive ? "正在演示" : "正在导航"
        default: return "准备出发"
        }
    }

    var rideDetail: String {
        if let navigationFailure { return navigationFailure }
        if navigation.stateName == "navigating" {
            if isDemoActive { return "模拟行驶过程，预览圆屏上的导航指引。" }
            return deviceReady ? "圆屏已连接，手机可以锁屏收好。" : "圆屏连接后，导航指引会自动同步。"
        }
        return phaseDetail
    }

    var rideIsLive: Bool {
        navigationFailure == nil && ["navigating", "rerouting"].contains(navigation.stateName)
    }

    var rideStatusColor: Color {
        if navigationFailure != nil { return Moto.caution }
        switch navigation.stateName {
        case "navigating", "arrived": return Moto.positive
        case "rerouting": return Moto.caution
        default: return Moto.inkTertiary
        }
    }

    var hasRideEstimate: Bool {
        ["navigating", "rerouting", "arrived"].contains(navigation.stateName)
    }

    var rideRemainingDuration: String { hasRideEstimate ? remainingDurationText : "—" }
    var rideRemainingDistance: String { hasRideEstimate ? remainingDistanceText : "—" }

    var rideArrivalTime: String {
        guard hasRideEstimate, navigation.remainingDurationS > 0 else { return "—" }
        let arrival = Date().addingTimeInterval(TimeInterval(navigation.remainingDurationS))
        return arrival.formatted(date: .omitted, time: .shortened)
    }

    var rideLocationText: String {
        if isDemoActive { return "演示位置" }
        return navigation.hasUsableFix ? "已获取" : "获取中"
    }

    var rideTrafficText: String {
        if isDemoActive { return "演示中" }
        if navigation.trafficRequestInFlight { return "更新中" }
        return navigation.networkName == "online" ? "在线" : "离线"
    }
}

extension PlaceSearchResult {
    var subtitle: String {
        let area = displayArea.isEmpty
            ? [city, district].filter { !$0.isEmpty }.joined(separator: " · ")
            : displayArea
        let parts = [area, address].filter { !$0.isEmpty }
        return parts.isEmpty ? "查看路线" : parts.joined(separator: " · ")
    }

    var distanceText: String? {
        guard let distanceM, distanceM >= 0 else { return nil }
        return distanceM >= 1_000
            ? String(format: "%.1f km", distanceM / 1_000)
            : "\(Int(distanceM.rounded())) m"
    }
}

extension RoutePreviewCandidate {
    var trafficColor: Color {
        switch trafficSummary {
        case "拥堵较多": return Moto.critical
        case "部分路段缓行": return Moto.caution
        case "路况顺畅": return Moto.positive
        default: return Moto.inkTertiary
        }
    }

    var shortTitle: String { ordinal == 0 ? "推荐" : "备选 \(ordinal)" }
}

@MainActor
func openSystemSettings() {
    guard let url = URL(string: UIApplication.openSettingsURLString) else { return }
    UIApplication.shared.open(url)
}
