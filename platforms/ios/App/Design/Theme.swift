import SwiftUI
import UIKit

// Glimpse design language — "Graphite".
//
// A monochrome system that matches the handlebar display: ink on paper by
// day, paper on ink by night. Colour is reserved for state (connected,
// caution, critical) so that it always means something.

enum Moto {
    // MARK: Colour tokens

    static let canvas = dynamic(light: 0xF2F2EF, dark: 0x09090A)
    static let surface = dynamic(light: 0xFFFFFF, dark: 0x151517)
    static let raised = dynamic(light: 0xE9E9E5, dark: 0x202023)
    static let ink = dynamic(light: 0x0E0E10, dark: 0xF3F4EF)
    static let inkSecondary = dynamic(light: 0x6B6B70, dark: 0x9D9DA2, highContrastLight: 0x4A4A4F, highContrastDark: 0xC4C4C8)
    static let inkTertiary = dynamic(light: 0xA3A3A8, dark: 0x5E5E63, highContrastLight: 0x6B6B70, highContrastDark: 0x8E8E93)
    static let onInk = dynamic(light: 0xF3F4EF, dark: 0x0E0E10)
    static let hairline = dynamic(light: 0x000000, lightAlpha: 0.08, dark: 0xFFFFFF, darkAlpha: 0.09)
    static let positive = dynamic(light: 0x16924F, dark: 0x69D494)
    static let caution = dynamic(light: 0xA97B00, dark: 0xE6C84F)
    static let critical = dynamic(light: 0xDC3128, dark: 0xFF4B43)

    /// UIKit twin of `ink`, for MapKit and SceneKit.
    static let inkUIColor = uiDynamic(light: 0x0E0E10, dark: 0xF3F4EF)

    // MARK: Metrics

    static let gutter: CGFloat = 20
    static let cardRadius: CGFloat = 24
    static let controlRadius: CGFloat = 18

    // MARK: Helpers

    private static func dynamic(
        light: UInt32, lightAlpha: CGFloat = 1,
        dark: UInt32, darkAlpha: CGFloat = 1,
        highContrastLight: UInt32? = nil, highContrastDark: UInt32? = nil
    ) -> Color {
        Color(uiColor: uiDynamic(
            light: light, lightAlpha: lightAlpha,
            dark: dark, darkAlpha: darkAlpha,
            highContrastLight: highContrastLight, highContrastDark: highContrastDark
        ))
    }

    private static func uiDynamic(
        light: UInt32, lightAlpha: CGFloat = 1,
        dark: UInt32, darkAlpha: CGFloat = 1,
        highContrastLight: UInt32? = nil, highContrastDark: UInt32? = nil
    ) -> UIColor {
        UIColor { traits in
            let isDark = traits.userInterfaceStyle == .dark
            let isHighContrast = traits.accessibilityContrast == .high
            let hex: UInt32
            if isDark {
                hex = isHighContrast ? (highContrastDark ?? dark) : dark
            } else {
                hex = isHighContrast ? (highContrastLight ?? light) : light
            }
            return UIColor(hex: hex, alpha: isDark ? darkAlpha : lightAlpha)
        }
    }
}

extension UIColor {
    convenience init(hex: UInt32, alpha: CGFloat = 1) {
        self.init(
            red: CGFloat((hex >> 16) & 0xFF) / 255,
            green: CGFloat((hex >> 8) & 0xFF) / 255,
            blue: CGFloat(hex & 0xFF) / 255,
            alpha: alpha
        )
    }
}

// MARK: - Typography

extension Font {
    /// Wide, engineered numerals for anything the rider reads at a glance.
    static func motoNumeral(_ style: Font.TextStyle, weight: Font.Weight = .semibold) -> Font {
        .system(style, design: .default, weight: weight).width(.expanded)
    }

    /// Small tracked capitals used for Latin kickers such as "Glimpse".
    static let motoKicker = Font.system(.caption2, design: .default, weight: .bold).width(.expanded)
}

// MARK: - Surfaces

struct MotoCardBackground: ViewModifier {
    var radius: CGFloat = Moto.cardRadius
    var fill: Color = Moto.surface

    func body(content: Content) -> some View {
        content
            .background(fill, in: RoundedRectangle(cornerRadius: radius, style: .continuous))
            .overlay {
                RoundedRectangle(cornerRadius: radius, style: .continuous)
                    .strokeBorder(Moto.hairline, lineWidth: 0.5)
            }
    }
}

extension View {
    func motoCard(radius: CGFloat = Moto.cardRadius, fill: Color = Moto.surface) -> some View {
        modifier(MotoCardBackground(radius: radius, fill: fill))
    }

    /// Floating chrome over maps and the device stage. Liquid Glass where the
    /// system provides it, a quiet material everywhere else.
    @ViewBuilder
    func motoGlass<S: Shape>(in shape: S, interactive: Bool = false) -> some View {
        if #available(iOS 26.0, *) {
            self.glassEffect(interactive ? .regular.interactive() : .regular, in: shape)
        } else {
            self
                .background(.ultraThinMaterial, in: shape)
                .overlay { shape.stroke(Moto.hairline, lineWidth: 0.5) }
        }
    }

    /// Full-screen paper/ink canvas behind custom screens and grouped lists.
    func motoCanvas() -> some View {
        self
            .scrollContentBackground(.hidden)
            .background(Moto.canvas.ignoresSafeArea())
    }
}

// MARK: - Buttons

/// The one decisive action on a screen: a solid ink capsule.
struct MotoPrimaryButtonStyle: ButtonStyle {
    var tint: Color = Moto.ink
    var foreground: Color = Moto.onInk
    @Environment(\.isEnabled) private var isEnabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline)
            .foregroundStyle(foreground)
            .frame(maxWidth: .infinity, minHeight: 56)
            .padding(.horizontal, 20)
            .background(tint.opacity(isEnabled ? 1 : 0.28), in: Capsule())
            .scaleEffect(configuration.isPressed ? 0.98 : 1)
            .opacity(configuration.isPressed ? 0.86 : 1)
            .animation(.snappy(duration: 0.18), value: configuration.isPressed)
            .contentShape(Capsule())
    }
}

/// Destructive but expected (ending a ride): tinted, not shouting.
struct MotoCriticalButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline)
            .foregroundStyle(Moto.critical)
            .frame(maxWidth: .infinity, minHeight: 56)
            .padding(.horizontal, 20)
            .background {
                ZStack {
                    Capsule().fill(Moto.surface)
                    Capsule().fill(Moto.critical.opacity(configuration.isPressed ? 0.22 : 0.13))
                }
            }
            .scaleEffect(configuration.isPressed ? 0.98 : 1)
            .animation(.snappy(duration: 0.18), value: configuration.isPressed)
            .contentShape(Capsule())
    }
}

/// Quiet secondary action on a raised capsule.
struct MotoSecondaryButtonStyle: ButtonStyle {
    var compact = false

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(compact ? .subheadline.weight(.semibold) : .headline)
            .foregroundStyle(Moto.ink)
            .frame(minHeight: compact ? 36 : 52)
            .padding(.horizontal, compact ? 14 : 20)
            .background(Moto.raised, in: Capsule())
            .scaleEffect(configuration.isPressed ? 0.97 : 1)
            .opacity(configuration.isPressed ? 0.8 : 1)
            .animation(.snappy(duration: 0.18), value: configuration.isPressed)
            .contentShape(Capsule())
    }
}

/// Generic press feedback for custom tappable cards and tiles.
struct MotoPressableStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .scaleEffect(configuration.isPressed ? 0.975 : 1)
            .opacity(configuration.isPressed ? 0.85 : 1)
            .animation(.snappy(duration: 0.18), value: configuration.isPressed)
    }
}

/// Round icon button floating over imagery.
struct MotoGlassIconButton: View {
    let systemImage: String
    let accessibilityLabel: String
    var size: CGFloat = 44
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: systemImage)
                .font(.system(size: size * 0.38, weight: .semibold))
                .foregroundStyle(Moto.ink)
                .frame(width: size, height: size)
                .contentShape(Circle())
        }
        .buttonStyle(MotoPressableStyle())
        .motoGlass(in: Circle(), interactive: true)
        .accessibilityLabel(accessibilityLabel)
    }
}

// MARK: - Small parts

/// A status lamp. Live states breathe softly unless Reduce Motion is on.
struct StatusLamp: View {
    let color: Color
    var isLive = false
    var size: CGFloat = 8
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var breathe = false

    var body: some View {
        Circle()
            .fill(color)
            .frame(width: size, height: size)
            .background {
                if isLive && !reduceMotion {
                    Circle()
                        .fill(color.opacity(0.35))
                        .frame(width: size, height: size)
                        .scaleEffect(breathe ? 2.6 : 1)
                        .opacity(breathe ? 0 : 1)
                        .animation(.easeOut(duration: 1.8).repeatForever(autoreverses: false), value: breathe)
                }
            }
            .onAppear { breathe = isLive }
            .onChange(of: isLive) { _, live in breathe = live }
            .accessibilityHidden(true)
    }
}

/// Section title used on custom (non-List) screens.
struct MotoSectionHeader<Accessory: View>: View {
    let title: String
    @ViewBuilder var accessory: () -> Accessory

    init(_ title: String, @ViewBuilder accessory: @escaping () -> Accessory = { EmptyView() }) {
        self.title = title
        self.accessory = accessory
    }

    var body: some View {
        HStack(alignment: .firstTextBaseline) {
            Text(title)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(Moto.inkSecondary)
                .accessibilityAddTraits(.isHeader)
            Spacer(minLength: 8)
            accessory()
        }
        .padding(.horizontal, 4)
    }
}

/// Rounded-square glyph badge for settings rows, monochrome like the brand.
struct MotoRowIcon: View {
    let systemImage: String
    var tint: Color = Moto.ink

    var body: some View {
        Image(systemName: systemImage)
            .font(.system(size: 15, weight: .semibold))
            .foregroundStyle(tint)
            .frame(width: 32, height: 32)
            .background(Moto.raised, in: RoundedRectangle(cornerRadius: 9, style: .continuous))
            .accessibilityHidden(true)
    }
}
