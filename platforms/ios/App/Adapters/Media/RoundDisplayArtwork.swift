import UIKit

/// Center-cropped album artwork, top row first, RGB565 in little-endian order.
enum RoundDisplayArtwork {
    static let side = 40

    static func pixels(from image: UIImage) -> Data? {
        guard image.size.width > 0, image.size.height > 0 else { return nil }
        let size = CGSize(width: side, height: side)
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        let tile = UIGraphicsImageRenderer(size: size, format: format).image { context in
            let bounds = CGRect(origin: .zero, size: size)
            context.cgContext.setFillColor(UIColor.black.cgColor)
            context.fill(bounds)
            let zoom = max(size.width / image.size.width, size.height / image.size.height)
            let w = image.size.width * zoom
            let h = image.size.height * zoom
            image.draw(in: CGRect(x: (size.width - w) / 2, y: (size.height - h) / 2,
                                  width: w, height: h))
        }
        guard let cgImage = tile.cgImage, let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }
        var rgba = [UInt8](repeating: 0, count: side * side * 4)
        let rendered = rgba.withUnsafeMutableBytes { buffer -> Bool in
            let flags = CGBitmapInfo.byteOrder32Big.rawValue | CGImageAlphaInfo.noneSkipLast.rawValue
            guard let bitmap = CGContext(data: buffer.baseAddress, width: side, height: side,
                                         bitsPerComponent: 8, bytesPerRow: side * 4,
                                         space: space, bitmapInfo: flags) else { return false }
            bitmap.draw(cgImage, in: CGRect(origin: .zero, size: size))
            return true
        }
        guard rendered else { return nil }
        var wire = Data(capacity: side * side * 2)
        for i in stride(from: 0, to: rgba.count, by: 4) {
            let pixel = UInt16(rgba[i] >> 3) << 11 | UInt16(rgba[i + 1] >> 2) << 5 | UInt16(rgba[i + 2] >> 3)
            wire.append(UInt8(truncatingIfNeeded: pixel))
            wire.append(UInt8(pixel >> 8))
        }
        return wire
    }
}
