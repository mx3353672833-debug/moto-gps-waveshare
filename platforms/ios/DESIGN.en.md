> **Language:** English · [中文](DESIGN.md)

> English edition of the Chinese document. The Chinese file is authoritative if the two differ.

# iOS App design system · Graphite

The App interface from 2026-11-29. The aim is a hardware maker's own companion App: product first,
very few controls, state readable at a glance.

## Principles

1. **Product first.** The top of home is a live 3D render of the round display, and its screen follows real state.
2. **One main line.** Search → choose route → ride, on one navigation stack. Display, maps and settings open as sheets.
3. **Monochrome plus state colour.** Ink and paper only; colour marks state (connected, caution, critical), so colour always means something.
4. **One decisive action per screen.** Start and End navigation are full-width capsules.
5. **Tuck away what is rare.** Gateway, privacy, licences, demo navigation and page order live in Settings.

## Information architecture

| Where | What |
| --- | --- |
| Home | Mark, settings gear, 3D display, connection capsule, search ("要去哪里？"), Action camera, Offline maps, recent searches |
| Home · search | Focusing the field folds the stage away and turns the page into search: results, recents, location scope, Cancel |
| Route | Route overview map on the top half, card with destination, route choices, save-along-route; Start at the bottom |
| Ride | Live mirror of the display, remaining time/distance/arrival, four connection tiles; End at the bottom; no back gesture, so a ride cannot end by accident |
| My display (sheet) | 3D display, connect/disconnect, display pages and brightness, action camera, negotiated protocol |
| Settings (sheet) | Display · Maps and navigation (offline maps, gateway) · Privacy · Licences |

Without a configured gateway, home shows a "接入导航服务" (Connect navigation service) card under the search field.

## Colour

Defined in `Moto` in `App/Design/Theme.swift`; light, dark and high contrast resolve automatically.

| Token | Light | Dark | Use |
| --- | --- | --- | --- |
| `canvas` | `#F2F2EF` | `#09090A` | Page background |
| `surface` | `#FFFFFF` | `#1C1C1E` | Cards |
| `raised` | `#E9E9E5` | `#2C2C2E` | Icon wells, secondary buttons |
| `ink` | `#0E0E10` | `#F3F4EF` | Text, primary button, selected route |
| `inkSecondary` | `#6B6B70` | `#9D9DA2` | Supporting text |
| `positive` | `#16924F` | `#69D494` | Connected, free flow |
| `caution` | `#A97B00` | `#E6C84F` | Connecting, slow, needs attention |
| `critical` | `#DC3128` | `#FF4B43` | Congestion, End navigation |

The dark values match the firmware's `kWhite`, `kGreen`, `kAmber` and `kRed` in `moto_nav_ui.cpp`.

## Type

- System font (PingFang for Chinese).
- Glanceable numbers use `Font.motoNumeral`: SF Pro expanded width with monospaced digits.
- The “Glimpse” wordmark uses a bold system face with tight tracking.
- Everything uses Dynamic Type styles; at accessibility sizes shortcuts and metrics stack vertically and the 3D stage shrinks.

## Components

| Component | Notes |
| --- | --- |
| `MotoPrimaryButtonStyle` | Solid ink capsule, 56 high, at most one per screen |
| `MotoCriticalButtonStyle` | Red-tinted capsule on an opaque base, for ending a ride |
| `MotoSecondaryButtonStyle` | Capsule on `raised` |
| `motoCard()` | `surface`, 24 pt radius, 0.5 pt hairline |
| `motoGlass(in:)` | Liquid Glass on iOS 26+, `ultraThinMaterial` before |
| `StatusLamp` | State lamp; live states breathe unless Reduce Motion is on |
| `MotoRowIcon` | Monochrome rounded-square icon for settings rows |
| `PlaceList` | Card of places with hairline separators and press highlight |

## 3D display

`App/Design/DeviceStage.swift` renders the Waveshare ESP32-S3-Touch-AMOLED-1.75C enclosure live in SceneKit. The body measures 55 mm across and 15.05 mm deep. The cover glass is 48.96 mm across and the active AMOLED area is 43.76 mm. A revolved side profile joins the rolled front edge to the rear lid. The side buttons, five apertures and USB dust cover follow the product photographs. [Waveshare reference](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.75C/)

The silver housing, cut edges, glass and rubber cover have separate material finishes. Drag sideways to inspect the sides and rear. Releasing the model returns it to its presentation angle. `RoundFace` draws the current connection or navigation state on a 466 px canvas, also used as a flat circular display during a ride. It reads “Waiting for phone” while scanning and “Connecting” once a device has been found and the connection has started.

## Brand

The mark is the display's bezel with a right-turn instruction breaking out through it: the ring is the
handlebar display, the arrow is why it exists — the next junction.

- Single geometry source: `App/Design/MotoMarkGeometry.swift` (shared by the in-app `MotoMark` and the asset generator).
- The App icon (default, dark and tinted appearances), launch mark, `assets/brand/moto-gps-mark.svg` and
  `assets/brand/moto-gps-app-icon.svg` are generated:

```sh
swiftc -O -parse-as-library platforms/ios/App/Design/MotoMarkGeometry.swift \
    scripts/ios/render_brand_assets.swift -o "$TMPDIR/render_brand_assets"
"$TMPDIR/render_brand_assets" "$PWD"
```

## Screenshot review

`UITests/DesignSnapshotTests.swift` captures every primary screen offline (light, dark, accessibility
text size) using the DEBUG-only launch arguments `--moto-ui-fixture` and `--moto-ui-fixture-route`
(the Jinan demo route, real OSM geometry); it makes no network requests and asks for no permissions:

```sh
xcodebuild test -project MotoGPS.xcodeproj -scheme MotoGPS \
  -destination 'platform=iOS Simulator,name=iPhone 18 Pro' \
  -resultBundlePath /tmp/design.xcresult \
  -only-testing:MotoGPSUITests/DesignSnapshotTests
xcrun xcresulttool export attachments --path /tmp/design.xcresult --output-path /tmp/design-shots
```
