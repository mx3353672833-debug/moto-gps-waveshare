import MotoNavigationCore
import SwiftUI

/// What the handlebar display is showing, reduced to the values the phone can
/// mirror faithfully. Used as the 3D model's screen texture and as the flat
/// mirror during a ride. Geometry follows `shared/nav_presenter`: a 466 px
/// canvas, heading-up, rider anchored at y = 253.7, 0.57 px per metre.
struct RoundFace: Equatable {
    enum Lifecycle: Equatable {
        case phoneOffline, connecting, connected, ready, planning

        var title: String {
            switch self {
            case .phoneOffline: return "Waiting for phone"
            case .connecting: return "Connecting"
            case .connected: return "Connected"
            case .ready: return "Ready to ride"
            case .planning: return "Building route"
            }
        }

        var subtitle: String {
            switch self {
            case .phoneOffline: return "请打开手机应用"
            case .connecting: return "正在建立连接"
            case .connected: return "连接成功"
            case .ready: return "请在手机选择目的地"
            case .planning: return "正在规划路线"
            }
        }
    }

    enum RideStatus: Equatable { case navigating, rerouting, offline, arrived }

    struct Ride: Equatable {
        var status: RideStatus
        var maneuverSymbol: String?
        var distanceValue: String
        var distanceUnit: String
        /// 0…1000, quantised so texture updates stay rare.
        var progressPermille: Int
        /// Route window in canvas pixels.
        var route: [CGPoint]
        var traffic: String
    }

    enum Content: Equatable {
        case lifecycle(Lifecycle)
        case ride(Ride)
    }

    var content: Content

    static let canvas: CGFloat = 466
    static let vehicle = CGPoint(x: 233, y: 196 * 466 / 360)
    static let pixelsPerMeter: Double = 0.44 * 466 / 360
}

// MARK: - Deriving the face from app state

extension RoundFace {
    @MainActor
    static func current(for model: AppModel) -> RoundFace {
        if model.isNavigationActive {
            let snapshot = model.navigation
            switch snapshot.stateName {
            case "navigating", "rerouting", "arrived":
                return RoundFace(content: .ride(ride(from: snapshot)))
            default:
                return RoundFace(content: .lifecycle(.planning))
            }
        }
        switch model.device.connection {
        case .connected:
            return RoundFace(content: .lifecycle(model.deviceReady ? .ready : .connected))
        case .connecting:
            return RoundFace(content: .lifecycle(.connecting))
        case .idle, .scanning, .failed, .bluetoothUnavailable:
            return RoundFace(content: .lifecycle(.phoneOffline))
        }
    }

    private static func ride(from snapshot: MotoNavCoreSnapshot) -> Ride {
        let status: RideStatus
        switch snapshot.stateName {
        case "rerouting": status = .rerouting
        case "arrived": status = .arrived
        default: status = snapshot.networkName == "offline" ? .offline : .navigating
        }

        var symbol: String?
        var value = ""
        var unit = ""
        if status == .arrived {
            symbol = "flag.checkered"
        } else if snapshot.hasNextManeuver {
            symbol = maneuverSymbol(snapshot.maneuverTypeName)
            let meters = max(0, snapshot.distanceToManeuverM)
            if meters >= 1_000 {
                value = String(format: "%.1f", meters / 1_000)
                unit = "km"
            } else {
                value = "\(Int((meters / 10).rounded()) * 10)"
                unit = "m"
            }
        }

        let progress = snapshot.totalDistanceM > 0
            ? min(1, max(0, snapshot.routeProgressM / snapshot.totalDistanceM))
            : 0

        return Ride(
            status: status,
            maneuverSymbol: symbol,
            distanceValue: value,
            distanceUnit: unit,
            progressPermille: Int((progress * 1_000).rounded()),
            route: projectedRoute(snapshot),
            traffic: snapshot.trafficName
        )
    }

    private static func projectedRoute(_ snapshot: MotoNavCoreSnapshot) -> [CGPoint] {
        guard snapshot.hasRouteView, snapshot.routeViewPoints.count >= 2 else { return [] }
        let originLatitude = snapshot.routeViewOriginLatitudeDeg
        let originLongitude = snapshot.routeViewOriginLongitudeDeg
        let metersPerDegree = Double.pi / 180 * 6_378_137.0
        let longitudeScale = cos(originLatitude * .pi / 180) * metersPerDegree * pixelsPerMeter
        let latitudeScale = metersPerDegree * pixelsPerMeter
        let heading = (snapshot.headingDeg.isFinite ? snapshot.headingDeg : 0) * .pi / 180
        let sinHeading = sin(heading)
        let cosHeading = cos(heading)
        return snapshot.routeViewPoints.map { point in
            let east = (point.longitudeDeg - originLongitude) * longitudeScale
            let north = (point.latitudeDeg - originLatitude) * latitudeScale
            let right = east * cosHeading - north * sinHeading
            let forward = east * sinHeading + north * cosHeading
            // Whole pixels keep the face Equatable-stable between tiny GPS updates.
            return CGPoint(
                x: (vehicle.x + right).rounded(),
                y: (vehicle.y - forward).rounded()
            )
        }
    }

    static func maneuverSymbol(_ typeName: String) -> String {
        switch ManeuverType(rawValue: typeName) ?? .unknown {
        case .slightLeft: return "arrow.up.left"
        case .left: return "arrow.turn.up.left"
        case .sharpLeft: return "arrow.turn.down.left"
        case .uTurnLeft: return "arrow.uturn.down"
        case .slightRight: return "arrow.up.right"
        case .right: return "arrow.turn.up.right"
        case .sharpRight: return "arrow.turn.down.right"
        case .uTurnRight: return "arrow.uturn.down"
        case .roundabout: return "arrow.triangle.turn.up.right.circle"
        case .exit: return "arrow.up.right"
        case .arrive: return "flag.checkered"
        case .continue, .unknown: return "arrow.up"
        }
    }
}

// MARK: - Drawing

/// The display drawn on a fixed 466 × 466 canvas, then scaled to fit.
struct RoundFaceView: View {
    let face: RoundFace

    var body: some View {
        GeometryReader { proxy in
            let side = min(proxy.size.width, proxy.size.height)
            RoundFaceCanvas(face: face)
                .scaleEffect(side / RoundFace.canvas, anchor: .center)
                .frame(width: proxy.size.width, height: proxy.size.height)
        }
        .aspectRatio(1, contentMode: .fit)
        .clipShape(Circle())
        .environment(\.colorScheme, .dark)
    }
}

struct RoundFaceCanvas: View {
    let face: RoundFace

    static let black = Color(red: 0x05 / 255, green: 0x06 / 255, blue: 0x07 / 255)
    static let white = Color(red: 0xF3 / 255, green: 0xF4 / 255, blue: 0xEF / 255)
    static let quiet = Color(red: 0x78 / 255, green: 0x7E / 255, blue: 0x7F / 255)
    static let soft = Color(red: 0xAE / 255, green: 0xB2 / 255, blue: 0xB0 / 255)
    static let minor = Color(red: 0x2B / 255, green: 0x30 / 255, blue: 0x33 / 255)
    static let amber = Color(red: 0xE6 / 255, green: 0xC8 / 255, blue: 0x4F / 255)
    static let green = Color(red: 0x69 / 255, green: 0xD4 / 255, blue: 0x94 / 255)
    static let red = Color(red: 0xFF / 255, green: 0x4B / 255, blue: 0x43 / 255)

    var body: some View {
        ZStack {
            Circle().fill(Self.black)
            switch face.content {
            case let .lifecycle(lifecycle): lifecycleLayer(lifecycle)
            case let .ride(ride): rideLayer(ride)
            }
        }
        .frame(width: RoundFace.canvas, height: RoundFace.canvas)
        .clipShape(Circle())
    }

    // MARK: Lifecycle (no route yet)

    private func lifecycleLayer(_ lifecycle: RoundFace.Lifecycle) -> some View {
        // Match the physical 466 px face. The phone has no board-battery telemetry.
        ZStack {
            Text("Glimpse")
                .font(.system(size: 20, weight: .regular))
                .tracking(0.5)
                .foregroundStyle(Self.soft)
                .position(x: 233, y: 65)
            lifecycleSymbol(lifecycle)
                .frame(width: 194, height: 194)
                .position(x: 233, y: 194)
            Text(lifecycle.title)
                .font(.system(size: 28, weight: .regular))
                .tracking(0.6)
                .foregroundStyle(lifecycle == .connected ? Self.green : Self.white)
                .position(x: 233, y: 296)
            Text(lifecycle.subtitle)
                .font(.system(size: 16))
                .foregroundStyle(lifecycle == .connected ? Self.green : Self.soft)
                .position(x: 233, y: 339)
        }
    }

    private func lifecycleSymbol(_ lifecycle: RoundFace.Lifecycle) -> some View {
        Canvas { context, size in
            // The shared LVGL renderer measures its symbol in a 150-unit square.
            context.scaleBy(x: size.width / 150, y: size.height / 150)
            let graphite = Color(red: 0x30 / 255, green: 0x35 / 255, blue: 0x39 / 255)
            func disc(_ x: CGFloat, _ y: CGFloat, _ diameter: CGFloat, _ color: Color) {
                let rect = CGRect(x: x - diameter / 2, y: y - diameter / 2,
                                  width: diameter, height: diameter)
                context.fill(Path(ellipseIn: rect), with: .color(color))
            }
            func line(_ points: [CGPoint], _ color: Color, width: CGFloat) {
                var path = Path()
                path.addLines(points)
                context.stroke(path, with: .color(color),
                               style: StrokeStyle(lineWidth: width, lineCap: .round, lineJoin: .round))
            }
            switch lifecycle {
            case .phoneOffline, .connecting:
                disc(31, 74, 54, Self.soft)
                disc(31, 74, 50, graphite)
                disc(31, 74, 43, Self.black)
                line([CGPoint(x: 23, y: 82), CGPoint(x: 31, y: 62),
                      CGPoint(x: 39, y: 82), CGPoint(x: 31, y: 78), CGPoint(x: 23, y: 82)],
                     Self.white, width: 2)
                let phone = CGRect(x: 103, y: 41, width: 34, height: 65)
                context.stroke(Path(roundedRect: phone, cornerRadius: 6),
                               with: .color(Self.white), lineWidth: 2)
                line([CGPoint(x: 117, y: 46), CGPoint(x: 123, y: 46)], Self.soft, width: 2)
                line([CGPoint(x: 115, y: 101), CGPoint(x: 125, y: 101)], Self.soft, width: 2)
                let ice = Color(red: 0xB8 / 255, green: 0xED / 255, blue: 0xF5 / 255)
                for i in 0..<3 {
                    let opacity = lifecycle == .connecting ? 0.4 + 0.26 * Double(i) : 0.78
                    disc(CGFloat(68 + 11 * i), 74, 3, ice.opacity(opacity))
                }
            case .connected:
                let halo = CGRect(x: 6.5, y: 4.5, width: 137, height: 137)
                context.stroke(Path(ellipseIn: halo), with: .color(Self.green.opacity(0.5)), lineWidth: 3)
                disc(75, 73, 92, Self.green)
                line([CGPoint(x: 53, y: 74), CGPoint(x: 69, y: 89), CGPoint(x: 99, y: 55)],
                     Self.black, width: 9)
            case .ready, .planning:
                let route = [CGPoint(x: 34, y: 113), CGPoint(x: 50, y: 91),
                             CGPoint(x: 80, y: 98), CGPoint(x: 111, y: 48)]
                line(route, graphite, width: 12)
                line(route, Self.white, width: 5)
                if lifecycle == .ready {
                    disc(34, 113, 25, Self.white.opacity(0.74))
                }
                disc(34, 113, 16, Self.white)
                let end = CGRect(x: 100.5, y: 37.5, width: 21, height: 21)
                context.stroke(Path(ellipseIn: end), with: .color(Self.white), lineWidth: 5)
                disc(111, 48, 7, Self.white)
            }
        }
    }

    // MARK: Ride

    private func rideLayer(_ ride: RoundFace.Ride) -> some View {
        ZStack(alignment: .topLeading) {
            if ride.route.count >= 2 {
                Path { path in path.addLines(ride.route) }
                    .stroke(Self.white, style: StrokeStyle(lineWidth: 15, lineCap: .round, lineJoin: .round))
            }

            RiderArrow()
                .fill(Self.white)
                .overlay { RiderArrow().stroke(Self.black, lineWidth: 3) }
                .frame(width: 38, height: 44)
                .position(x: RoundFace.vehicle.x, y: RoundFace.vehicle.y + 6)

            progressArc(ride)

            if ride.status == .rerouting || ride.status == .offline {
                Text(ride.status == .rerouting ? "REROUTING" : "OFFLINE")
                    .font(.system(size: 16, weight: .bold).width(.expanded))
                    .tracking(1.4)
                    .foregroundStyle(Self.amber)
                    .frame(width: RoundFace.canvas)
                    .position(x: RoundFace.canvas / 2, y: 64)
            }

            if let symbol = ride.maneuverSymbol {
                HStack(alignment: .firstTextBaseline, spacing: 10) {
                    Image(systemName: symbol)
                        .font(.system(size: 44, weight: .bold))
                        .foregroundStyle(Self.white)
                        .alignmentGuide(.firstTextBaseline) { $0[.bottom] - 4 }
                    if ride.status == .arrived {
                        Text("ARRIVED")
                            .font(.system(size: 30, weight: .bold).width(.expanded))
                            .foregroundStyle(Self.white)
                    } else {
                        Text(ride.distanceValue)
                            .font(.system(size: 54, weight: .bold).width(.expanded))
                            .monospacedDigit()
                            .foregroundStyle(Self.white)
                        Text(ride.distanceUnit)
                            .font(.system(size: 22, weight: .semibold).width(.expanded))
                            .foregroundStyle(Self.quiet)
                    }
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 6)
                .background(Self.black.opacity(0.72), in: Capsule())
                .fixedSize()
                .position(x: RoundFace.canvas / 2, y: 362)
            }
        }
        .frame(width: RoundFace.canvas, height: RoundFace.canvas)
    }

    private func progressArc(_ ride: RoundFace.Ride) -> some View {
        let tint: Color
        switch ride.traffic {
        case "slow": tint = Self.amber
        case "congested", "severe": tint = Self.red
        default: tint = Self.white
        }
        // Bottom arc from 125° to 55° (y-down), i.e. a 70° sweep under the readout.
        let start = 125.0
        let sweep = 70.0
        let fraction = Double(ride.progressPermille) / 1_000
        return ZStack {
            ArcShape(startDegrees: start, sweepDegrees: -sweep)
                .stroke(Self.minor, style: StrokeStyle(lineWidth: 7, lineCap: .round))
            ArcShape(startDegrees: start, sweepDegrees: -sweep * fraction)
                .stroke(tint, style: StrokeStyle(lineWidth: 7, lineCap: .round))
        }
        .frame(width: 424, height: 424)
        .position(x: RoundFace.canvas / 2, y: RoundFace.canvas / 2)
    }
}

/// The fixed heading-up rider arrow.
struct RiderArrow: Shape {
    func path(in rect: CGRect) -> Path {
        var path = Path()
        path.move(to: CGPoint(x: rect.midX, y: rect.minY))
        path.addLine(to: CGPoint(x: rect.maxX, y: rect.maxY))
        path.addLine(to: CGPoint(x: rect.midX, y: rect.minY + rect.height * 0.72))
        path.addLine(to: CGPoint(x: rect.minX, y: rect.maxY))
        path.closeSubpath()
        return path
    }
}

struct ArcShape: Shape {
    var startDegrees: Double
    var sweepDegrees: Double

    func path(in rect: CGRect) -> Path {
        var path = Path()
        path.addArc(
            center: CGPoint(x: rect.midX, y: rect.midY),
            radius: min(rect.width, rect.height) / 2,
            startAngle: .degrees(startDegrees),
            endAngle: .degrees(startDegrees + sweepDegrees),
            clockwise: sweepDegrees < 0
        )
        return path
    }
}
