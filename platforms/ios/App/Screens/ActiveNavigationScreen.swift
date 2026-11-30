import SwiftUI

/// The ride: a live mirror of the handlebar display, the three numbers that
/// matter, and the health of every link. The phone can go in a pocket.
struct ActiveNavigationScreen: View {
    @ObservedObject var model: AppModel
    let present: (MotoSheet) -> Void

    @Environment(\.dynamicTypeSize) private var dynamicTypeSize

    var body: some View {
        ScrollView {
            VStack(spacing: 26) {
                header
                mirror
                metrics
                statusGrid
                if model.isDemoActive {
                    Label("演示中的位置与行驶过程为模拟数据 · 道路 © OpenStreetMap contributors", systemImage: "info.circle")
                        .font(.footnote)
                        .foregroundStyle(Moto.inkSecondary)
                        .fixedSize(horizontal: false, vertical: true)
                        .frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            .padding(.horizontal, Moto.gutter)
            .padding(.top, 8)
            .padding(.bottom, 24)
        }
        .scrollIndicators(.hidden)
        .background(Moto.canvas.ignoresSafeArea())
        .safeAreaInset(edge: .bottom, spacing: 0) { endBar }
        .navigationTitle(model.isDemoActive ? "演示导航" : "导航中")
        .navigationBarTitleDisplayMode(.inline)
        .navigationBarBackButtonHidden(true)
        .toolbar {
            ToolbarItem(placement: .topBarTrailing) {
                Button { present(.maps) } label: {
                    Image(systemName: "map")
                }
                .accessibilityLabel("离线地图")
                .accessibilityIdentifier("ride-maps-button")
            }
        }
    }

    // MARK: Header

    private var header: some View {
        VStack(spacing: 8) {
            HStack(spacing: 8) {
                CameraRecordingIndicator(camera: model.actionCamera)
                StatusLamp(color: model.rideStatusColor, isLive: model.rideIsLive)
                Text(model.rideTitle)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(Moto.ink)
            }
            Text(model.activeDestinationName)
                .font(.title2.weight(.bold))
                .foregroundStyle(Moto.ink)
                .multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
            Text(model.rideDetail)
                .font(.subheadline)
                .foregroundStyle(model.navigationFailure == nil ? Moto.inkSecondary : Moto.caution)
                .multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
        }
        .frame(maxWidth: .infinity)
        .accessibilityElement(children: .combine)
    }

    // MARK: Mirror of the round display

    private var mirror: some View {
        let side: CGFloat = dynamicTypeSize.isAccessibilitySize ? 200 : 270
        return RoundFaceView(face: RoundFace.current(for: model))
            .frame(width: side, height: side)
            .overlay(Circle().strokeBorder(Moto.hairline, lineWidth: 1))
            .padding(.vertical, 6)
            .accessibilityElement(children: .ignore)
            .accessibilityLabel("圆屏画面")
            .accessibilityValue(mirrorAccessibilityValue)
    }

    private var mirrorAccessibilityValue: String {
        guard model.navigation.hasNextManeuver else { return model.rideTitle }
        let instruction = model.navigation.instructionText
        let distance = Int(model.navigation.distanceToManeuverM.rounded())
        return instruction.isEmpty ? "\(distance) 米后转向" : "\(distance) 米后，\(instruction)"
    }

    // MARK: Metrics

    private var metrics: some View {
        let layout = dynamicTypeSize.isAccessibilitySize
            ? AnyLayout(VStackLayout(alignment: .leading, spacing: 16))
            : AnyLayout(HStackLayout(alignment: .top, spacing: 0))
        return layout {
            metric("剩余时间", model.rideRemainingDuration)
            divider
            metric("剩余路程", model.rideRemainingDistance)
            divider
            metric("预计到达", model.rideArrivalTime)
        }
        .padding(.vertical, 18)
        .padding(.horizontal, 6)
        .motoCard()
    }

    @ViewBuilder
    private var divider: some View {
        if !dynamicTypeSize.isAccessibilitySize {
            Rectangle().fill(Moto.hairline).frame(width: 0.5, height: 44).padding(.top, 4)
        }
    }

    private func metric(_ title: String, _ value: String) -> some View {
        VStack(spacing: 6) {
            Text(value)
                .font(.motoNumeral(.title3, weight: .bold))
                .monospacedDigit()
                .foregroundStyle(Moto.ink)
                .lineLimit(1)
                .minimumScaleFactor(0.7)
            Text(title)
                .font(.caption.weight(.medium))
                .foregroundStyle(Moto.inkSecondary)
        }
        .frame(maxWidth: .infinity)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("\(title)，\(value)")
    }

    // MARK: Status

    private var statusGrid: some View {
        let columns = dynamicTypeSize.isAccessibilitySize
            ? [GridItem(.flexible())]
            : [GridItem(.flexible(), spacing: 10), GridItem(.flexible(), spacing: 10)]
        return VStack(alignment: .leading, spacing: 10) {
            MotoSectionHeader("连接状态")
            LazyVGrid(columns: columns, spacing: 10) {
                Button { present(.device) } label: {
                    StatusTile(
                        title: "圆屏",
                        value: model.deviceStatusText,
                        systemImage: "circle.circle",
                        color: model.deviceStatusColor
                    )
                }
                .buttonStyle(MotoPressableStyle())
                .accessibilityIdentifier("device-summary-button")
                StatusTile(
                    title: "手机定位",
                    value: model.rideLocationText,
                    systemImage: "location.fill",
                    color: model.navigation.hasUsableFix || model.isDemoActive ? Moto.positive : Moto.caution
                )
                StatusTile(
                    title: "路况",
                    value: model.rideTrafficText,
                    systemImage: "car.side.fill",
                    color: model.navigation.networkName == "online" || model.isDemoActive ? Moto.positive : Moto.inkTertiary
                )
                SurroundingMapStatusTile(store: model.surroundingMap)
            }
        }
    }

    private var endBar: some View {
        Button(action: model.stopNavigation) {
            Label("结束导航", systemImage: "stop.fill")
        }
        .buttonStyle(MotoCriticalButtonStyle())
        .accessibilityLabel("结束导航")
        .accessibilityIdentifier("primary-navigation-action")
        .padding(.horizontal, Moto.gutter)
        .padding(.top, 12)
        .padding(.bottom, 6)
        .background {
            LinearGradient(colors: [Moto.canvas.opacity(0), Moto.canvas], startPoint: .top, endPoint: .center)
                .ignoresSafeArea()
        }
    }
}

struct StatusTile: View {
    let title: String
    let value: String
    let systemImage: String
    let color: Color

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: systemImage)
                .font(.system(size: 15, weight: .semibold))
                .foregroundStyle(Moto.ink)
                .frame(width: 34, height: 34)
                .background(Moto.raised, in: Circle())
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text(title)
                    .font(.caption.weight(.medium))
                    .foregroundStyle(Moto.inkSecondary)
                HStack(spacing: 6) {
                    Circle().fill(color).frame(width: 6, height: 6)
                    Text(value)
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(Moto.ink)
                        .lineLimit(2)
                        .minimumScaleFactor(0.8)
                }
            }
            Spacer(minLength: 0)
        }
        .padding(12)
        .frame(maxWidth: .infinity, minHeight: 64, alignment: .leading)
        .motoCard(radius: 20)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("\(title)，\(value)")
    }
}

private struct SurroundingMapStatusTile: View {
    @ObservedObject var store: SurroundingMapStore

    var body: some View {
        StatusTile(
            title: "周边地图",
            value: store.statusText,
            systemImage: "map.fill",
            color: Moto.inkTertiary
        )
    }
}
