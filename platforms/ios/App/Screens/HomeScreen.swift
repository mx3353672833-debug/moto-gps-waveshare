import SwiftUI

/// Home: the device on a stage, one search field, two shortcuts and recent
/// places. Focusing the field turns the page into search in place.
struct HomeScreen: View {
    @ObservedObject var model: AppModel
    let present: (MotoSheet) -> Void

    @FocusState private var searchFocused: Bool
    @State private var showsAMapConsent = false
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var colorScheme

    private var isSearching: Bool { searchFocused || !model.destinationQuery.isEmpty }

    var body: some View {
        ScrollView {
            VStack(spacing: 0) {
                if !isSearching {
                    topBar
                        .transition(.opacity)
                    hero
                        .transition(.opacity.combined(with: .scale(scale: 0.94, anchor: .top)))
                }
                searchRow
                    .padding(.top, isSearching ? 10 : 22)
                if isSearching {
                    searchContent
                        .transition(.opacity.combined(with: .move(edge: .bottom)))
                } else {
                    homeContent
                        .transition(.opacity)
                }
            }
            .padding(.bottom, 36)
        }
        .alert("使用高德导航？", isPresented: $showsAMapConsent) {
            Button("同意并继续") { model.openDrivingPlanner() }
            Button("取消", role: .cancel) {}
        } message: {
            Text("高德会使用位置、搜索内容、起终点和设备信息。你可以在“隐私与数据”查看高德隐私政策。")
        }
        .scrollDismissesKeyboard(.interactively)
        .scrollIndicators(.hidden)
        .background(backdrop)
        .toolbar(.hidden, for: .navigationBar)
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("完成") { searchFocused = false }
            }
        }
        .animation(reduceMotion ? nil : .smooth(duration: 0.4), value: isSearching)
        .onChange(of: model.selectedPlace) { _, place in
            if place != nil { searchFocused = false }
        }
        .onChange(of: model.isNavigationActive) { _, active in
            if active { searchFocused = false }
        }
    }

    // MARK: - Stage

    private var backdrop: some View {
        ZStack {
            Moto.canvas
            RadialGradient(
                colors: [colorScheme == .dark ? Color.white.opacity(0.085) : Color.white.opacity(0.95), .clear],
                center: UnitPoint(x: 0.5, y: 0.24),
                startRadius: 0,
                endRadius: 380
            )
            .opacity(isSearching ? 0 : 1)
        }
        .ignoresSafeArea()
    }

    private var topBar: some View {
        HStack {
            MotoLockup(height: 21)
            Spacer()
            CameraRecordingIndicator(camera: model.actionCamera)
            MotoGlassIconButton(systemImage: "gearshape", accessibilityLabel: "设置") {
                searchFocused = false
                present(.settings)
            }
            .accessibilityIdentifier("settings-button")
        }
        .padding(.horizontal, Moto.gutter)
        .padding(.top, 4)
    }

    private var hero: some View {
        VStack(spacing: 4) {
            DeviceStage(face: RoundFace.current(for: model))
                .containerRelativeFrame(.vertical) { length, _ in
                    dynamicTypeSize.isAccessibilitySize
                        ? min(length * 0.25, 185)
                        : min(max(length * 0.36, 200), 350)
                }
            deviceStatusPill
        }
    }

    private var homeDeviceStatus: String {
        switch model.device.connection {
        case .idle: return "圆屏未连接"
        case .connected where model.deviceReady: return "圆屏已连接"
        default: return model.deviceStatusText
        }
    }

    private var deviceStatusPill: some View {
        Button {
            searchFocused = false
            present(.device)
        } label: {
            HStack(spacing: 9) {
                StatusLamp(color: model.deviceStatusColor, isLive: model.deviceIsBusy)
                Text(homeDeviceStatus)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(Moto.ink)
                    .multilineTextAlignment(.leading)
                Image(systemName: "chevron.right")
                    .font(.caption.weight(.bold))
                    .foregroundStyle(Moto.inkSecondary)
            }
            .padding(.horizontal, 16)
            .frame(minHeight: 44)
            .contentShape(Capsule())
        }
        .buttonStyle(MotoPressableStyle())
        .motoGlass(in: Capsule(), interactive: true)
        .accessibilityElement(children: .ignore)
        .accessibilityAddTraits(.isButton)
        .accessibilityLabel("我的圆屏")
        .accessibilityValue(model.deviceStatusText)
        .accessibilityHint("查看连接和圆屏设置")
        .accessibilityIdentifier("device-details-button")
    }

    // MARK: - Search field

    private var searchRow: some View {
        HStack(spacing: 12) {
            HStack(spacing: 12) {
                Image(systemName: "magnifyingglass")
                    .font(.body.weight(.semibold))
                    .foregroundStyle(Moto.inkSecondary)
                    .accessibilityHidden(true)
                TextField(
                    "",
                    text: $model.destinationQuery,
                    prompt: Text("要去哪里？").foregroundStyle(Moto.inkSecondary)
                )
                .font(.title3.weight(.medium))
                .foregroundStyle(Moto.ink)
                .accessibilityIdentifier("destination-search-field")
                .accessibilityLabel("搜索目的地")
                .focused($searchFocused)
                .submitLabel(.search)
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .onSubmit {
                    model.submitDestinationSearch()
                    searchFocused = false
                }
                if !model.destinationQuery.isEmpty {
                    Button {
                        model.clearDestination()
                        searchFocused = true
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .font(.body)
                            .foregroundStyle(Moto.inkTertiary)
                            .frame(minWidth: 32, minHeight: 44)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("清空搜索")
                }
            }
            .padding(.horizontal, 18)
            .frame(minHeight: isSearching ? 52 : 62)
            .motoCard(radius: isSearching ? 18 : 22)
            .shadow(color: .black.opacity(colorScheme == .dark || isSearching ? 0 : 0.07), radius: 20, y: 10)
            .contentShape(Rectangle())
            .onTapGesture { searchFocused = true }

            if isSearching {
                Button("取消") {
                    model.clearDestination()
                    searchFocused = false
                }
                .font(.body.weight(.medium))
                .foregroundStyle(Moto.ink)
                .transition(.move(edge: .trailing).combined(with: .opacity))
                .accessibilityIdentifier("search-cancel-button")
            }
        }
        .padding(.horizontal, Moto.gutter)
    }

    // MARK: - Home content

    private var homeContent: some View {
        VStack(spacing: 28) {
            if !model.isGatewayConfigured { gatewayCard }
            if model.supportsAMapNavigation {
                ShortcutTile(title: "高德驾车导航", subtitle: "用高德搜索目的地和规划路线", systemImage: "car") {
                    showsAMapConsent = true
                }
                .accessibilityIdentifier("amap-driving-button")
            }
            shortcuts
            recentSection
        }
        .padding(.horizontal, Moto.gutter)
        .padding(.top, 20)
    }

    private var gatewayCard: some View {
        Button {
            searchFocused = false
            present(.gateway)
        } label: {
            HStack(alignment: .center, spacing: 14) {
                MotoRowIcon(systemImage: "point.3.connected.trianglepath.dotted")
                VStack(alignment: .leading, spacing: 3) {
                    Text("接入导航服务")
                        .font(.headline)
                        .foregroundStyle(Moto.ink)
                    Text("填写你部署的网关地址后，就能搜索地点、规划路线。")
                        .font(.subheadline)
                        .foregroundStyle(Moto.inkSecondary)
                        .fixedSize(horizontal: false, vertical: true)
                        .multilineTextAlignment(.leading)
                }
                Spacer(minLength: 4)
                Image(systemName: "chevron.right")
                    .font(.footnote.weight(.bold))
                    .foregroundStyle(Moto.inkTertiary)
            }
            .padding(16)
            .motoCard()
        }
        .buttonStyle(MotoPressableStyle())
        .accessibilityIdentifier("gateway-setup-button")
    }

    @ViewBuilder
    private var shortcuts: some View {
        let layout = dynamicTypeSize.isAccessibilitySize
            ? AnyLayout(VStackLayout(spacing: 12))
            : AnyLayout(HStackLayout(spacing: 12))
        layout {
            HomeCameraShortcut(camera: model.actionCamera) {
                searchFocused = false
                present(.camera)
            }

            ShortcutTile(
                title: "离线地图",
                subtitle: "提前保存城市与沿途",
                systemImage: "arrow.down.to.line"
            ) {
                searchFocused = false
                present(.maps)
            }
            .accessibilityIdentifier("map-downloads-button")
        }
    }

    @ViewBuilder
    private var recentSection: some View {
        if model.recentPlaces.isEmpty {
            VStack(spacing: 6) {
                Text("还没有最近的目的地")
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(Moto.ink)
                Text("搜索地点或地址，选好路线就出发。")
                    .font(.footnote)
                    .foregroundStyle(Moto.inkSecondary)
            }
            .multilineTextAlignment(.center)
            .frame(maxWidth: .infinity)
            .padding(.vertical, 8)
        } else {
            VStack(alignment: .leading, spacing: 10) {
                MotoSectionHeader("最近搜索") {
                    Button("清空", action: model.clearRecentPlaces)
                        .font(.subheadline)
                        .foregroundStyle(Moto.inkSecondary)
                        .accessibilityLabel("清空最近搜索")
                }
                PlaceList(
                    places: model.recentPlaces,
                    symbol: "clock.arrow.circlepath",
                    identifierPrefix: "recent-place",
                    onSelect: select
                )
            }
        }
    }

    // MARK: - Search content

    private var searchContent: some View {
        VStack(alignment: .leading, spacing: 14) {
            if model.destinationQuery.isEmpty {
                recentSection
            } else if model.isSearchingPlaces {
                HStack(spacing: 12) {
                    ProgressView()
                    Text("正在搜索…").foregroundStyle(Moto.inkSecondary)
                }
                .frame(maxWidth: .infinity, minHeight: 64)
                .motoCard()
                .accessibilityElement(children: .combine)
            } else if !model.placeResults.isEmpty {
                MotoSectionHeader("搜索结果")
                PlaceList(
                    places: model.placeResults,
                    symbol: "mappin",
                    identifierPrefix: "place-result",
                    onSelect: select
                )
            } else {
                searchEmptyState
            }

            if !model.destinationQuery.isEmpty {
                searchScopeNote
            }
        }
        .padding(.horizontal, Moto.gutter)
        .padding(.top, 18)
    }

    private var searchScopeNote: some View {
            VStack(alignment: .leading, spacing: 6) {
                Label(model.searchScopeText, systemImage: "location")
                    .font(.footnote)
                    .foregroundStyle(Moto.inkSecondary)
                if model.searchLocationStatus == .permissionDenied {
                    Button("前往设置开启定位") { openSystemSettings() }
                        .font(.footnote.weight(.semibold))
                }
            }
            .padding(.horizontal, 4)
    }

    private var searchEmptyState: some View {
        VStack(spacing: 10) {
            Image(systemName: model.placeSearchFailure == nil ? "character.cursor.ibeam" : "magnifyingglass")
                .font(.system(size: 26, weight: .medium))
                .foregroundStyle(Moto.inkTertiary)
                .accessibilityHidden(true)
            Text(model.placeSearchFailure == nil ? "输入地点名称" : "暂无结果")
                .font(.headline)
                .foregroundStyle(Moto.ink)
            Text(model.placeSearchFailure ?? "至少输入两个字，例如“奥体中心”。")
                .font(.subheadline)
                .foregroundStyle(Moto.inkSecondary)
                .multilineTextAlignment(.center)
            if model.placeSearchFailure != nil {
                Button("重新搜索", action: model.submitDestinationSearch)
                    .buttonStyle(MotoSecondaryButtonStyle(compact: true))
                    .padding(.top, 4)
            }
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, 28)
        .padding(.horizontal, 20)
        .motoCard()
    }

    private func select(_ place: PlaceSearchResult) {
        searchFocused = false
        model.selectPlace(place)
    }
}

// MARK: - Parts

private struct HomeCameraShortcut: View {
    @ObservedObject var camera: ActionCameraController
    let action: () -> Void

    var body: some View {
        let state = camera.snapshot
        let active = state.telemetryConnected || [.ready, .recording, .starting, .stopping, .recordingCommandFailed, .commandFailed].contains(state.phase)
        ShortcutTile(
            title: active ? "运动相机" : "连接运动相机",
            subtitle: active ? state.statusTitle : "DJI Osmo · Insta360",
            systemImage: "video.fill",
            action: action
        )
        .accessibilityIdentifier("connect-camera-button")
    }
}

private struct ShortcutTile: View {
    let title: String
    let subtitle: String
    let systemImage: String
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            VStack(alignment: .leading, spacing: 0) {
                Image(systemName: systemImage)
                    .font(.system(size: 17, weight: .bold))
                    .foregroundStyle(Moto.onInk)
                    .frame(width: 40, height: 40)
                    .background(Moto.ink, in: Circle())
                Spacer(minLength: 16)
                Text(title)
                    .font(.headline)
                    .foregroundStyle(Moto.ink)
                Text(subtitle)
                    .font(.footnote)
                    .foregroundStyle(Moto.inkSecondary)
                    .fixedSize(horizontal: false, vertical: true)
                    .padding(.top, 3)
            }
            .multilineTextAlignment(.leading)
            .frame(maxWidth: .infinity, minHeight: 116, alignment: .topLeading)
            .padding(16)
            .motoCard()
            .contentShape(RoundedRectangle(cornerRadius: Moto.cardRadius, style: .continuous))
        }
        .buttonStyle(MotoPressableStyle())
    }
}

/// A card of tappable places with hairline separators.
struct PlaceList: View {
    let places: [PlaceSearchResult]
    let symbol: String
    let identifierPrefix: String
    let onSelect: (PlaceSearchResult) -> Void
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize

    var body: some View {
        VStack(spacing: 0) {
            ForEach(Array(places.enumerated()), id: \.offset) { index, place in
                Button { onSelect(place) } label: { row(place) }
                    .buttonStyle(RowHighlightStyle())
                    .accessibilityIdentifier("\(identifierPrefix)-\(index)")
                if index < places.count - 1 {
                    Rectangle()
                        .fill(Moto.hairline)
                        .frame(height: 0.5)
                        .padding(.leading, 66)
                }
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: Moto.cardRadius, style: .continuous))
        .motoCard()
    }

    private func row(_ place: PlaceSearchResult) -> some View {
        HStack(spacing: 14) {
            Image(systemName: symbol)
                .font(.system(size: 14, weight: .bold))
                .foregroundStyle(Moto.ink)
                .frame(width: 36, height: 36)
                .background(Moto.raised, in: Circle())
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 3) {
                Text(place.name)
                    .font(.body.weight(.medium))
                    .foregroundStyle(Moto.ink)
                    .fixedSize(horizontal: false, vertical: true)
                Text(place.subtitle)
                    .font(.subheadline)
                    .foregroundStyle(Moto.inkSecondary)
                    .lineLimit(dynamicTypeSize.isAccessibilitySize ? nil : 1)
            }
            .multilineTextAlignment(.leading)
            Spacer(minLength: 8)
            if let distance = place.distanceText {
                Text(distance)
                    .font(.footnote.weight(.medium))
                    .monospacedDigit()
                    .foregroundStyle(Moto.inkSecondary)
            }
        }
        .padding(.horizontal, 15)
        .padding(.vertical, 12)
        .frame(minHeight: 60)
        .contentShape(Rectangle())
    }
}

struct RowHighlightStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .background(configuration.isPressed ? Moto.raised.opacity(0.7) : Color.clear)
    }
}
