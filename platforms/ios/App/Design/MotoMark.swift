import SwiftUI

/// The Glimpse mark as a resolution-independent shape.
struct MotoMarkShape: Shape {
    enum Part { case all, ring, route, arrow }
    var part: Part = .all

    func path(in rect: CGRect) -> Path {
        var path = Path()
        if part == .all || part == .ring {
            path.addPath(Path(MotoMarkGeometry.path(MotoMarkGeometry.ringOutline(), in: rect)))
        }
        if part == .all || part == .route {
            path.addPath(Path(MotoMarkGeometry.path(MotoMarkGeometry.routeOutline(), in: rect)))
        }
        if part == .all || part == .arrow {
            path.addPath(Path(MotoMarkGeometry.path(MotoMarkGeometry.arrow(), in: rect)))
        }
        return path
    }
}

struct MotoMark: View {
    var color: Color = Moto.ink

    var body: some View {
        MotoMarkShape()
            .fill(color, style: FillStyle(eoFill: false))
            .aspectRatio(1, contentMode: .fit)
            .accessibilityHidden(true)
    }
}

/// Mark + "Glimpse" wordmark.
struct MotoLockup: View {
    var height: CGFloat = 22
    var color: Color = Moto.ink

    var body: some View {
        HStack(spacing: height * 0.38) {
            MotoMark(color: color)
                .frame(width: height, height: height)
            Text("Glimpse")
                .font(.system(size: height * 0.92, weight: .bold))
                .tracking(-height * 0.025)
                .foregroundStyle(color)
                .lineLimit(1)
                .fixedSize()
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Glimpse")
        .accessibilityAddTraits(.isHeader)
    }
}
