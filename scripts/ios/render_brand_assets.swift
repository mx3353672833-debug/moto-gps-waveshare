// Renders the Glimpse app icon, launch mark and brand SVGs from the single
// source of truth in platforms/ios/App/Design/MotoMarkGeometry.swift.
//
//   swiftc -O -parse-as-library platforms/ios/App/Design/MotoMarkGeometry.swift \
//       scripts/ios/render_brand_assets.swift -o "$TMPDIR/render_brand_assets"
//   "$TMPDIR/render_brand_assets" <repo-root>
//
// macOS only (CoreGraphics + ImageIO). No network, no third-party tools.

import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

let root = URL(fileURLWithPath: CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : FileManager.default.currentDirectoryPath)
let assets = root.appendingPathComponent("platforms/ios/App/Assets.xcassets")
let brand = root.appendingPathComponent("assets/brand")
let space = CGColorSpace(name: CGColorSpace.sRGB)!

func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> CGColor {
    CGColor(
        colorSpace: space,
        components: [CGFloat((hex >> 16) & 0xFF) / 255, CGFloat((hex >> 8) & 0xFF) / 255, CGFloat(hex & 0xFF) / 255, alpha]
    )!
}

let paper: UInt32 = 0xF3F4EF
let ink: UInt32 = 0x0E0E10

func render(_ size: Int, opaque: Bool, _ draw: (CGContext, CGFloat) -> Void) -> CGImage {
    let context = CGContext(
        data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0, space: space,
        bitmapInfo: (opaque ? CGImageAlphaInfo.noneSkipLast : CGImageAlphaInfo.premultipliedLast).rawValue
    )!
    // Work in a y-down space so the design-box geometry maps directly.
    context.translateBy(x: 0, y: CGFloat(size))
    context.scaleBy(x: 1, y: -1)
    context.setShouldAntialias(true)
    context.interpolationQuality = .high
    draw(context, CGFloat(size))
    return context.makeImage()!
}

func write(_ image: CGImage, to url: URL) {
    try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
    let destination = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil)!
    CGImageDestinationAddImage(destination, image, nil)
    CGImageDestinationFinalize(destination)
    print("wrote", url.path.replacingOccurrences(of: root.path + "/", with: ""))
}

/// Draws the mark into `rect`; `metallic` gives the ring a turned-aluminium sheen.
func drawMark(_ c: CGContext, in rect: CGRect, fill: CGColor, metallic: Bool) {
    let ring = MotoMarkGeometry.path(MotoMarkGeometry.ringOutline(), in: rect)
    let route = MotoMarkGeometry.path(MotoMarkGeometry.routeOutline(), in: rect)
    let arrow = MotoMarkGeometry.path(MotoMarkGeometry.arrow(), in: rect)

    if metallic {
        c.saveGState()
        c.addPath(ring)
        c.clip()
        let gradient = CGGradient(colorsSpace: space, colors: [
            color(0xFFFFFF), color(0xC9CACC), color(0xF4F4F2), color(0x8E8F93), color(0xE6E6E3),
        ] as CFArray, locations: [0, 0.3, 0.52, 0.78, 1])!
        c.drawLinearGradient(gradient, start: CGPoint(x: rect.minX, y: rect.minY), end: CGPoint(x: rect.maxX, y: rect.maxY), options: [])
        c.restoreGState()
    } else {
        c.addPath(ring)
        c.setFillColor(fill)
        c.fillPath()
    }
    c.setFillColor(fill)
    c.addPath(route)
    c.fillPath()
    c.addPath(arrow)
    c.fillPath()
}

func markRect(_ size: CGFloat, scale: CGFloat) -> CGRect {
    let side = size * scale
    // The route runs out to the right; nudge left so the glyph's mass is centred.
    return CGRect(x: (size - side) / 2 - size * 0.012, y: (size - side) / 2, width: side, height: side)
}

// MARK: App icon

let iconDefault = render(1024, opaque: true) { c, size in
    let background = CGGradient(colorsSpace: space, colors: [color(0x232326), color(0x0B0B0C), color(0x040405)] as CFArray, locations: [0, 0.55, 1])!
    c.drawLinearGradient(background, start: .zero, end: CGPoint(x: 0, y: size), options: [])
    // Soft overhead light.
    let glow = CGGradient(colorsSpace: space, colors: [color(0xFFFFFF, 0.10), color(0xFFFFFF, 0)] as CFArray, locations: [0, 1])!
    c.drawRadialGradient(glow, startCenter: CGPoint(x: size / 2, y: size * 0.18), startRadius: 0,
                         endCenter: CGPoint(x: size / 2, y: size * 0.18), endRadius: size * 0.7, options: [])
    drawMark(c, in: markRect(size, scale: 0.66), fill: color(paper), metallic: true)
}

let iconDark = render(1024, opaque: false) { c, size in
    drawMark(c, in: markRect(size, scale: 0.66), fill: color(paper), metallic: true)
}

let iconTinted = render(1024, opaque: true) { c, size in
    c.setFillColor(color(0x000000))
    c.fill(CGRect(x: 0, y: 0, width: size, height: size))
    drawMark(c, in: markRect(size, scale: 0.66), fill: color(0xFFFFFF), metallic: false)
}

func svgPath(_ path: CGPath) -> String {
    var d = ""
    func f(_ v: CGFloat) -> String { String(format: "%.2f", v) }
    path.applyWithBlock { element in
        let p = element.pointee.points
        switch element.pointee.type {
        case .moveToPoint: d += "M\(f(p[0].x)) \(f(p[0].y))"
        case .addLineToPoint: d += "L\(f(p[0].x)) \(f(p[0].y))"
        case .addQuadCurveToPoint: d += "Q\(f(p[0].x)) \(f(p[0].y)) \(f(p[1].x)) \(f(p[1].y))"
        case .addCurveToPoint: d += "C\(f(p[0].x)) \(f(p[0].y)) \(f(p[1].x)) \(f(p[1].y)) \(f(p[2].x)) \(f(p[2].y))"
        case .closeSubpath: d += "Z"
        @unknown default: break
        }
    }
    return d
}


@main
enum RenderBrandAssets {
    static func main() {
        let iconSet = assets.appendingPathComponent("AppIcon.appiconset")
        try? FileManager.default.removeItem(at: iconSet.appendingPathComponent("MotoGPS-AppIcon.png"))
        write(iconDefault, to: iconSet.appendingPathComponent("AppIcon.png"))
        write(iconDark, to: iconSet.appendingPathComponent("AppIcon-Dark.png"))
        write(iconTinted, to: iconSet.appendingPathComponent("AppIcon-Tinted.png"))
        try! """
        {
          "images" : [
            { "filename" : "AppIcon.png", "idiom" : "universal", "platform" : "ios", "size" : "1024x1024" },
            {
              "appearances" : [ { "appearance" : "luminosity", "value" : "dark" } ],
              "filename" : "AppIcon-Dark.png", "idiom" : "universal", "platform" : "ios", "size" : "1024x1024"
            },
            {
              "appearances" : [ { "appearance" : "luminosity", "value" : "tinted" } ],
              "filename" : "AppIcon-Tinted.png", "idiom" : "universal", "platform" : "ios", "size" : "1024x1024"
            }
          ],
          "info" : { "author" : "xcode", "version" : 1 }
        }

        """.write(to: iconSet.appendingPathComponent("Contents.json"), atomically: true, encoding: .utf8)

        // MARK: Launch mark (96 pt, ink by day, paper by night)

        let launchSet = assets.appendingPathComponent("LaunchLogo.imageset")
        for old in ["MotoGPS-LaunchLogo.png", "MotoGPS-LaunchLogo@2x.png", "MotoGPS-LaunchLogo@3x.png"] {
            try? FileManager.default.removeItem(at: launchSet.appendingPathComponent(old))
        }
        var launchEntries: [String] = []
        for (suffix, hex, appearance) in [("", ink, nil), ("-Dark", paper, "dark")] as [(String, UInt32, String?)] {
            for scale in 1 ... 3 {
                let pixels = 96 * scale
                let image = render(pixels, opaque: false) { c, size in
                    drawMark(c, in: CGRect(x: 0, y: 0, width: size, height: size), fill: color(hex), metallic: false)
                }
                let name = "LaunchMark\(suffix)@\(scale)x.png"
                write(image, to: launchSet.appendingPathComponent(name))
                let appearanceJSON = appearance.map { "\"appearances\" : [ { \"appearance\" : \"luminosity\", \"value\" : \"\($0)\" } ], " } ?? ""
                launchEntries.append("    { \(appearanceJSON)\"filename\" : \"\(name)\", \"idiom\" : \"universal\", \"scale\" : \"\(scale)x\" }")
            }
        }
        try! """
        {
          "images" : [
        \(launchEntries.joined(separator: ",\n"))
          ],
          "info" : { "author" : "xcode", "version" : 1 }
        }

        """.write(to: launchSet.appendingPathComponent("Contents.json"), atomically: true, encoding: .utf8)

        // MARK: Brand SVGs

        let markPaths = [MotoMarkGeometry.ringOutline(), MotoMarkGeometry.routeOutline(), MotoMarkGeometry.arrow()]
            .map(svgPath).joined()

        try! """
        <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100" viewBox="0 0 100 100">
          <path fill="#0E0E10" fill-rule="nonzero" d="\(markPaths)"/>
        </svg>

        """.write(to: brand.appendingPathComponent("moto-gps-mark.svg"), atomically: true, encoding: .utf8)
        print("wrote assets/brand/moto-gps-mark.svg")

        try! """
        <svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">
          <defs>
            <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0" stop-color="#232326"/><stop offset="0.55" stop-color="#0B0B0C"/><stop offset="1" stop-color="#040405"/>
            </linearGradient>
          </defs>
          <rect width="1024" height="1024" fill="url(#bg)"/>
          <g transform="translate(\(String(format: "%.2f", (1024 - 1024 * 0.66) / 2 - 1024 * 0.012)) \(String(format: "%.2f", (1024 - 1024 * 0.66) / 2))) scale(\(String(format: "%.4f", 1024 * 0.66 / 100)))">
            <path fill="#F3F4EF" d="\(markPaths)"/>
          </g>
        </svg>

        """.write(to: brand.appendingPathComponent("moto-gps-app-icon.svg"), atomically: true, encoding: .utf8)
        print("wrote assets/brand/moto-gps-app-icon.svg")
    }
}
