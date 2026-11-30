import SceneKit
import SwiftUI
import UIKit

/// A real-time 3D render of the handlebar display. The body is built from
/// parametric geometry with physically based aluminium and glass; the screen
/// shows a live `RoundFace`, so the model always reflects what the hardware
/// is showing. Drag sideways to turn it.
struct DeviceStage: View {
    var face: RoundFace
    var interactive = true

    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        GeometryReader { proxy in
            ZStack {
                // Soft contact shadow, drawn in 2D so it stays cheap and clean.
                Ellipse()
                    .fill(Color.black.opacity(colorScheme == .dark ? 0.75 : 0.22))
                    .frame(width: proxy.size.width * 0.42, height: proxy.size.height * 0.07)
                    .blur(radius: proxy.size.height * 0.035)
                    .offset(y: proxy.size.height * 0.41)

                DeviceSceneView(
                    face: face,
                    interactive: interactive,
                    animated: !reduceMotion,
                    isDark: colorScheme == .dark
                )
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Glimpse 圆屏")
        .accessibilityValue(accessibilityDescription)
    }

    private var accessibilityDescription: String {
        switch face.content {
        case let .lifecycle(lifecycle): return lifecycle.subtitle
        case .ride: return "正在显示导航"
        }
    }
}

private struct DeviceSceneView: UIViewRepresentable {
    let face: RoundFace
    let interactive: Bool
    let animated: Bool
    let isDark: Bool

    func makeCoordinator() -> DeviceSceneController { DeviceSceneController() }

    func makeUIView(context: Context) -> SCNView {
        let view = SCNView(frame: .zero, options: nil)
        view.backgroundColor = .clear
        view.isOpaque = false
        view.antialiasingMode = .multisampling4X
        // SceneKit draws on changes. A drag raises the frame-rate ceiling.
        view.preferredFramesPerSecond = 30
        view.scene = context.coordinator.scene
        view.pointOfView = context.coordinator.cameraNode
        view.isPlaying = false
        view.rendersContinuously = false
        view.isUserInteractionEnabled = interactive
        let pan = UIPanGestureRecognizer(target: context.coordinator, action: #selector(DeviceSceneController.handlePan(_:)))
        pan.delegate = context.coordinator
        view.addGestureRecognizer(pan)
        return view
    }

    func updateUIView(_ view: SCNView, context: Context) {
        let controller = context.coordinator
        view.isUserInteractionEnabled = interactive
        controller.setAppearance(dark: isDark)
        controller.setIdleMotion(animated)
        controller.show(face)
    }

    static func dismantleUIView(_ view: SCNView, coordinator: DeviceSceneController) {
        view.isPlaying = false
        view.scene = nil
    }
}

@MainActor
final class DeviceSceneController: NSObject, UIGestureRecognizerDelegate {
    let scene = SCNScene()
    let cameraNode = SCNNode()

    private let turntable = SCNNode()   // user drag
    private let floatNode = SCNNode()   // idle motion
    private let device = SCNNode()
    private let screenMaterial = SCNMaterial()
    private var renderedFace: RoundFace?
    private var isDark: Bool?
    private var idleMotion: Bool?
    private var dragStart = SCNVector3Zero

    // Millimetres from Waveshare's ESP32-S3-Touch-AMOLED-1.75C dimension drawing:
    // Ø55 × 15.05 body, Ø48.96 cover glass, Ø43.76 illuminated AMOLED.
    // The intermediate radii follow the side elevation and rear product photograph.
    private typealias Section = (r: Float, z: Float)
    private let shell: [Section] = [
        (24.50, 7.30), (24.67, 7.29), (24.90, 7.20), (25.28, 6.99),
        (25.73, 6.64), (26.20, 6.15), (26.66, 5.48), (27.04, 4.66),
        (27.32, 3.62), (27.47, 2.51), (27.50, 1.42), (27.43, 0.24),
        (27.24, -0.98), (26.92, -2.15), (26.47, -3.19),
        (25.93, -4.09), (25.29, -4.88)
    ]

    private let restAngles = SCNVector3(-0.22, -0.57, -0.07)
    private lazy var alloy = Self.finish(0.77, metal: 0.88, roughness: 0.39)
    private lazy var backAlloy = Self.finish(0.73, metal: 0.85, roughness: 0.43)
    private lazy var cutEdge = Self.finish(0.84, metal: 0.94, roughness: 0.22)
    private lazy var seam = Self.finish(0.13, metal: 0.34, roughness: 0.49)
    private lazy var inside = Self.finish(0.056, metal: 0.06, roughness: 0.83)
    private lazy var glass = Self.coverFinish()

    override init() {
        super.init()
        buildScene()
    }

    private static func finish(_ value: CGFloat, metal: CGFloat, roughness: CGFloat) -> SCNMaterial {
        let material = SCNMaterial()
        material.lightingModel = .physicallyBased
        material.diffuse.contents = UIColor(white: value, alpha: 1)
        material.metalness.contents = metal
        material.roughness.contents = roughness
        return material
    }

    private static func coverFinish() -> SCNMaterial {
        let material = SCNMaterial()
        material.lightingModel = .blinn
        material.diffuse.contents = UIColor(white: 0.010, alpha: 1)
        material.specular.contents = UIColor(white: 0.19, alpha: 1)
        material.shininess = 0.7
        material.reflective.contents = UIColor.white
        material.reflective.intensity = 0.075
        return material
    }

    private func buildScene() {
        scene.background.contents = UIColor.clear
        let camera = SCNCamera()
        camera.projectionDirection = .vertical
        camera.fieldOfView = 20
        camera.zNear = 10
        camera.zFar = 400
        camera.wantsHDR = false
        cameraNode.camera = camera
        cameraNode.position = SCNVector3(0, 0, 182)
        scene.rootNode.addChildNode(cameraNode)

        let key = SCNNode()
        key.light = SCNLight()
        key.light?.type = .directional
        key.light?.intensity = 430
        key.eulerAngles = SCNVector3(-0.61, -0.62, 0)
        scene.rootNode.addChildNode(key)
        let sideLight = SCNNode()
        sideLight.light = SCNLight()
        sideLight.light?.type = .directional
        sideLight.light?.intensity = 420
        sideLight.eulerAngles = SCNVector3(0.21, 1.18, 0)
        scene.rootNode.addChildNode(sideLight)
        scene.rootNode.addChildNode(turntable)
        turntable.addChildNode(floatNode)
        floatNode.addChildNode(device)
        device.eulerAngles = restAngles

        // The front housing rolls all the way into the flank. The removable
        // rear lid begins on the taper and ends in a broad, almost flat crown.
        addLathe(shell, alloy)
        addLathe([(25.29,-4.88), (25.18,-4.90), (25.08,-5.01), (25.12,-5.07)], seam)
        addLathe([(25.12,-5.07), (24.90,-5.30), (24.44,-5.70), (23.85,-6.08),
                  (23.12,-6.43), (22.20,-6.75), (21.10,-7.04), (19.68,-7.30),
                  (18.18,-7.46), (16.60,-7.525), (0,-7.525)], backAlloy)

        // The printed black mask surrounds a separately sized live panel.
        // The polished glass edge and the OLED both receive the same studio
        // reflections. Emission lights only the pixels of the live face.
        addLathe([(24.44,7.22), (24.47,7.26), (24.50,7.30)], seam)
        addLathe([(21.86,7.50), (23.15,7.50), (23.85,7.46),
                  (24.22,7.36), (24.44,7.22), (24.49,7.07)], glass)
        let face = SCNPlane(width: 43.76, height: 43.76)
        face.cornerRadius = 21.88
        face.cornerSegmentCount = 48
        screenMaterial.lightingModel = glass.lightingModel
        screenMaterial.diffuse.contents = glass.diffuse.contents
        screenMaterial.roughness.contents = glass.roughness.contents
        screenMaterial.specular.contents = glass.specular.contents
        screenMaterial.shininess = glass.shininess
        screenMaterial.reflective.contents = glass.reflective.contents
        screenMaterial.reflective.intensity = glass.reflective.intensity
        face.materials = [screenMaterial]
        let panel = SCNNode(geometry: face)
        panel.position.z = 7.50
        device.addChildNode(panel)

        // Features are wrapped around the curved aluminium wall. Each patch
        // has a perimeter, bevel, and face, including the dark hole interiors.
        for (angle, length) in [(40.5 as Float, 8.0 as Float), (-37.0, 5.2)] {
            let button = capsule(width: length, height: 2.75)
            addDetail(angle: angle, z: 2.2, outline: button,
                      layers: [(1.10,0.02,seam), (1.0,0.07,inside),
                               (0.94,0.25,cutEdge), (0.82,0.37,alloy)])
        }
        for i in -2...2 {
            portHole(angle: Float(i) * 4.7, z: 1.55, diameter: 1.32)
        }
        // Auxiliary openings visible on the opposite flank and by the USB cap.
        portHole(angle: 118, z: 2.2, diameter: 1.38)
        portHole(angle: -116, z: 1.5, diameter: 1.34)
        portHole(angle: -122, z: 1.5, diameter: 1.34)

        let plug = capsule(width: 17.0, height: 7.7)
        let rubber = Self.finish(0.49, metal: 0.03, roughness: 0.67)
        addDetail(angle: -90, z: -0.22, outline: plug,
                  layers: [(1.0,0.015,cutEdge), (0.976,0.10,seam),
                           (0.935,0.15,rubber), (0.86,0.20,rubber)])
    }

    /// Surface of revolution with normals from the actual meridian slope.
    /// Each adjacent pair shares its vertices, eliminating visible ring bands.
    private func addLathe(_ profile: [Section], _ material: SCNMaterial) {
        let count = 192
        var points = [SCNVector3]()
        var normals = [SCNVector3]()
        var indices = [UInt32]()
        for (j, p) in profile.enumerated() {
            let previous = profile[max(0,j-1)]
            let next = profile[min(j+1,profile.count-1)]
            let dr = next.r - previous.r, dz = next.z - previous.z
            let length = hypot(dr,dz)
            for i in 0..<count {
                let angle = Float(i) * 2 * .pi / Float(count)
                let c = cos(angle), s = sin(angle)
                points.append(SCNVector3(c*p.r, s*p.r, p.z))
                normals.append(SCNVector3(-dz/length*c, -dz/length*s, dr/length))
                if j+1 < profile.count {
                    let a = UInt32(j*count+i), b = UInt32(j*count+(i+1)%count)
                    let step = UInt32(count)
                    indices += [a,a+step,b, b,a+step,b+step]
                }
            }
        }
        let element = SCNGeometryElement(indices: indices, primitiveType: .triangles)
        let geometry = SCNGeometry(sources: [SCNGeometrySource(vertices: points), SCNGeometrySource(normals: normals)], elements: [element])
        geometry.materials = [material]
        device.addChildNode(SCNNode(geometry: geometry))
    }

    private func radius(at z: Float) -> Float {
        for (upper, lower) in zip(shell, shell.dropFirst()) where z >= lower.z {
            let t = (upper.z - z) / (upper.z - lower.z)
            return upper.r + t * (lower.r - upper.r)
        }
        return shell.last!.r
    }

    /// A capsule in unwrapped tangential/axial coordinates, wound outwards.
    private func capsule(width: Float, height: Float) -> [SIMD2<Float>] {
        let r = height/2, straight = (width-height)/2
        var outline = [SIMD2<Float>]()
        for side in 0...1 {
            for i in 0...16 {
                let a = Float(i) * .pi/16 + (side == 0 ? -.pi/2 : .pi/2)
                outline.append(SIMD2((side == 0 ? straight : -straight) + cos(a)*r, sin(a)*r))
            }
        }
        return outline
    }

    private func portHole(angle: Float, z: Float, diameter: Float) {
        let circle = (0..<24).map { i in
            let a = Float(i) * .pi / 12
            return SIMD2(cos(a), sin(a)) * diameter / 2
        }
        addDetail(angle: angle, z: z, outline: circle,
                  layers: [(1.09,0.012,alloy), (1.0,0.034,seam), (0.84,0.016,inside)])
    }

    private func addDetail(angle: Float, z: Float, outline: [SIMD2<Float>],
                           layers: [(scale: Float, lift: Float, material: SCNMaterial)]) {
        let count = outline.count, base = angle * .pi / 180
        func vertex(_ p: SIMD2<Float>, _ lift: Float) -> SCNVector3 {
            let phi = base + p.x / 27.5, axial = z + p.y
            let r = radius(at: axial) + lift
            return SCNVector3(r*cos(phi), r*sin(phi), axial)
        }
        var positions = [SCNVector3]()
        var elements = [SCNGeometryElement]()
        var triangles = [Int32]()
        for (j, layer) in layers.enumerated() {
            positions += outline.map { vertex($0 * layer.scale, layer.lift) }
            guard j > 0 else { continue }
            var idx = [Int32]()
            for i in 0..<count {
                let a = Int32((j-1)*count+i), b = Int32((j-1)*count+(i+1)%count)
                let n = Int32(count)
                idx += [a,b,a+n, b,b+n,a+n]
            }
            triangles += idx
            elements.append(SCNGeometryElement(indices:idx, primitiveType:.triangles))
        }
        // Tessellate the curved top in concentric rings, so a wide rubber
        // cover follows the body without chords disappearing into the shell.
        let last = layers[layers.count-1]
        var cap = [Int32]()
        for k in 1...6 {
            let start = positions.count - count
            positions += outline.map { vertex($0 * last.scale * (1-Float(k)/7), last.lift) }
            for i in 0..<count {
                let a = Int32(start+i), b = Int32(start+(i+1)%count), n = Int32(count)
                cap += [a,b,a+n, b,b+n,a+n]
            }
        }
        let centre = Int32(positions.count)
        positions.append(vertex(.zero,last.lift))
        for i in 0..<count {
            cap += [centre-Int32(count)+Int32(i), centre-Int32(count)+Int32((i+1)%count), centre]
        }
        elements.append(SCNGeometryElement(indices:cap, primitiveType:.triangles))
        triangles += cap
        var normals = Array(repeating: SIMD3<Float>.zero, count: positions.count)
        let xyz = positions.map { SIMD3<Float>($0.x, $0.y, $0.z) }
        for i in stride(from: 0, to: triangles.count, by: 3) {
            let a = Int(triangles[i]), b = Int(triangles[i + 1]), c = Int(triangles[i + 2])
            let normal = simd_cross(xyz[b] - xyz[a], xyz[c] - xyz[a])
            normals[a] += normal
            normals[b] += normal
            normals[c] += normal
        }
        let directions = normals.map { normal -> SCNVector3 in
            let unit = simd_length_squared(normal) > 0 ? simd_normalize(normal) : SIMD3<Float>(1, 0, 0)
            return SCNVector3(unit.x, unit.y, unit.z)
        }
        let geometry = SCNGeometry(sources: [SCNGeometrySource(vertices: positions), SCNGeometrySource(normals: directions)], elements: elements)
        geometry.materials = layers.map { $0.material }
        device.addChildNode(SCNNode(geometry:geometry))
    }

    // MARK: State

    func setAppearance(dark: Bool) {
        guard isDark != dark else { return }
        isDark = dark
        scene.lightingEnvironment.contents = Self.studioEnvironment(dark: dark)
        scene.lightingEnvironment.intensity = dark ? 1.4 : 1.0
    }

    func setIdleMotion(_ enabled: Bool) {
        guard idleMotion != enabled else { return }
        idleMotion = enabled
        floatNode.removeAllActions()
        floatNode.position = SCNVector3Zero
        floatNode.eulerAngles = SCNVector3Zero
        guard enabled else { return }
        floatNode.eulerAngles.y = -0.09
        let settle = SCNAction.rotateTo(x: 0, y: 0, z: 0, duration: 1.25)
        settle.timingMode = .easeOut
        floatNode.runAction(settle)
    }

    func show(_ face: RoundFace) {
        guard face != renderedFace else { return }
        let renderer = ImageRenderer(content: RoundFaceCanvas(face: face))
        renderer.scale = 1
        renderer.isOpaque = true
        guard let image = renderer.uiImage else { return }
        renderedFace = face
        SCNTransaction.begin()
        SCNTransaction.animationDuration = idleMotion == false ? 0 : 0.35
        screenMaterial.emission.contents = image
        SCNTransaction.commit()
    }

    // MARK: Interaction

    @objc func handlePan(_ gesture: UIPanGestureRecognizer) {
        guard let view = gesture.view else { return }
        let translation = gesture.translation(in: view)
        switch gesture.state {
        case .began:
            (view as? SCNView)?.preferredFramesPerSecond = 60
            dragStart = turntable.eulerAngles
            turntable.removeAllActions()
        case .changed:
            let yaw = dragStart.y + Float(translation.x) * 0.009
            let pitch = max(-0.35, min(0.35, dragStart.x + Float(translation.y) * 0.004))
            turntable.eulerAngles = SCNVector3(pitch, yaw, 0)
        default:
            // Settle back to the resting pose, taking the shortest way round.
            var yaw = turntable.eulerAngles.y.truncatingRemainder(dividingBy: 2 * .pi)
            if yaw > .pi { yaw -= 2 * .pi }
            if yaw < -.pi { yaw += 2 * .pi }
            turntable.eulerAngles.y = yaw
            SCNTransaction.begin()
            SCNTransaction.animationDuration = idleMotion == false ? 0 : 1.1
            SCNTransaction.animationTimingFunction = CAMediaTimingFunction(controlPoints: 0.22, 1.25, 0.36, 1)
            SCNTransaction.completionBlock = { [weak view] in
                (view as? SCNView)?.preferredFramesPerSecond = 30
            }
            turntable.eulerAngles = SCNVector3Zero
            SCNTransaction.commit()
        }
    }

    func gestureRecognizerShouldBegin(_ gestureRecognizer: UIGestureRecognizer) -> Bool {
        // Only horizontal drags turn the model; vertical drags scroll the page.
        guard let pan = gestureRecognizer as? UIPanGestureRecognizer, let view = pan.view else { return true }
        let velocity = pan.velocity(in: view)
        return abs(velocity.x) > abs(velocity.y) * 1.2
    }

    // MARK: Generated textures

    /// An equirectangular "photo studio": a graded cyclorama with large soft
    /// boxes. Its reflections are what make the aluminium read as metal.
    private static func studioEnvironment(dark: Bool) -> UIImage {
        let size = CGSize(width: 1024, height: 512)
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        let image = UIGraphicsImageRenderer(size: size, format: format).image { context in
            let cg = context.cgContext
            let space = CGColorSpaceCreateDeviceRGB()
            let colors: [CGColor] = dark
                ? [UIColor(white: 0.30, alpha: 1).cgColor, UIColor(white: 0.10, alpha: 1).cgColor, UIColor(white: 0.03, alpha: 1).cgColor]
                : [UIColor(white: 0.96, alpha: 1).cgColor, UIColor(white: 0.66, alpha: 1).cgColor, UIColor(white: 0.30, alpha: 1).cgColor]
            let gradient = CGGradient(colorsSpace: space, colors: colors as CFArray, locations: [0, 0.5, 1])!
            cg.drawLinearGradient(gradient, start: .zero, end: CGPoint(x: 0, y: size.height), options: [])

            func softbox(_ rect: CGRect, _ white: CGFloat, blur: CGFloat) {
                cg.saveGState()
                cg.setShadow(offset: .zero, blur: blur, color: UIColor(white: white, alpha: 1).cgColor)
                cg.setFillColor(UIColor(white: white, alpha: 1).cgColor)
                cg.fill(rect)
                cg.restoreGState()
            }
            if !dark {
                // Black flags: a horizon band and two verticals give the rim
                // the dark reflections that make metal look like metal.
                softbox(CGRect(x: 0, y: 236, width: 1024, height: 34), 0.12, blur: 26)
                softbox(CGRect(x: 520, y: 60, width: 70, height: 300), 0.18, blur: 30)
                softbox(CGRect(x: 880, y: 80, width: 90, height: 280), 0.22, blur: 30)
            }
            // Key softbox (front-left, high), rim strip (right), ceiling panel.
            softbox(CGRect(x: 300, y: 70, width: 170, height: 120), 1.0, blur: 40)
            softbox(CGRect(x: 660, y: 90, width: 36, height: 260), dark ? 0.95 : 1.0, blur: 24)
            softbox(CGRect(x: 0, y: 0, width: 1024, height: 22), dark ? 0.6 : 1.0, blur: 30)
            softbox(CGRect(x: 120, y: 150, width: 60, height: 160), dark ? 0.45 : 0.9, blur: 28)
            // Floor bounce.
            cg.setFillColor(UIColor(white: dark ? 0.06 : 0.42, alpha: 1).cgColor)
            cg.fill(CGRect(x: 0, y: 420, width: 1024, height: 92))
        }
        return image
    }

}
