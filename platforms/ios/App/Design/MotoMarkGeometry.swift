import CoreGraphics
import Foundation

/// Geometry of the Glimpse mark, shared by the app (SwiftUI) and the asset
/// generator (`scripts/ios/render_brand_assets.swift`). CoreGraphics only.
///
/// The mark is the product in one glyph: the round display's bezel, and the
/// turn-by-turn instruction it exists to show — a right turn that breaks out
/// through the ring. Coordinates are a 100 × 100 design box, y pointing down.
enum MotoMarkGeometry {
    static let designSize: CGFloat = 100
    static let center = CGPoint(x: 50, y: 50)
    static let ringRadius: CGFloat = 40
    /// The bezel is lighter than the instruction, so the turn leads.
    static let ringStrokeWidth: CGFloat = 6.5
    static let routeStrokeWidth: CGFloat = 9

    /// Height of the horizontal run, where the turn leaves the ring.
    private static let runY: CGFloat = 35
    private static let stemX: CGFloat = 39
    private static let stemBottom: CGFloat = 77
    private static let turnRadius: CGFloat = 12
    private static let headBaseX: CGFloat = 75
    private static let headTipX: CGFloat = 95
    private static let headHalfHeight: CGFloat = 12
    /// Air between the arrowhead and the cut ends of the ring.
    private static let clearance: CGFloat = 3

    /// The bezel ring, as a centre-line path (stroke with `ringStrokeWidth`, round caps).
    static func ringCenterline() -> CGPath {
        let margin = (ringStrokeWidth / 2 + clearance) / ringRadius
        let upper = asin((runY - headHalfHeight - center.y) / ringRadius) - margin
        let lower = asin((runY + headHalfHeight - center.y) / ringRadius) + margin
        let path = CGMutablePath()
        path.addArc(center: center, radius: ringRadius, startAngle: lower, endAngle: upper + 2 * .pi, clockwise: false)
        return path
    }

    /// Stem, turn and run up to the arrowhead, as a centre line.
    static func routeCenterline() -> CGPath {
        let path = CGMutablePath()
        path.move(to: CGPoint(x: stemX, y: stemBottom))
        path.addLine(to: CGPoint(x: stemX, y: runY + turnRadius))
        path.addQuadCurve(to: CGPoint(x: stemX + turnRadius, y: runY), control: CGPoint(x: stemX, y: runY))
        path.addLine(to: CGPoint(x: headBaseX + 2, y: runY))
        return path
    }

    /// The arrowhead, a filled triangle with softened corners.
    static func arrow() -> CGPath {
        let top = CGPoint(x: headBaseX, y: runY - headHalfHeight)
        let tip = CGPoint(x: headTipX, y: runY)
        let bottom = CGPoint(x: headBaseX, y: runY + headHalfHeight)
        let path = CGMutablePath()
        path.move(to: CGPoint(x: headBaseX, y: runY))
        path.addArc(tangent1End: top, tangent2End: tip, radius: 1.6)
        path.addArc(tangent1End: tip, tangent2End: bottom, radius: 1.6)
        path.addArc(tangent1End: bottom, tangent2End: top, radius: 1.6)
        path.closeSubpath()
        return path
    }

    static func ringOutline() -> CGPath {
        ringCenterline().copy(strokingWithWidth: ringStrokeWidth, lineCap: .round, lineJoin: .round, miterLimit: 4)
    }

    static func routeOutline() -> CGPath {
        routeCenterline().copy(strokingWithWidth: routeStrokeWidth, lineCap: .round, lineJoin: .round, miterLimit: 4)
    }

    /// Transform mapping the design box into `rect`, preserving aspect ratio.
    static func transform(into rect: CGRect) -> CGAffineTransform {
        let scale = min(rect.width, rect.height) / designSize
        let dx = rect.midX - designSize * scale / 2
        let dy = rect.midY - designSize * scale / 2
        return CGAffineTransform(translationX: dx, y: dy).scaledBy(x: scale, y: scale)
    }

    static func path(_ source: CGPath, in rect: CGRect) -> CGPath {
        var transform = transform(into: rect)
        return source.copy(using: &transform) ?? source
    }
}
