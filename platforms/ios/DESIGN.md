> **语言 / Language:** 中文 · [English](DESIGN.en.md)

# iOS App 设计规范 · Graphite

2026-11-29 起的 App 界面。目标是像硬件公司自己的配套 App：产品在前，操作极少，
状态一眼可读。

## 原则

1. **产品在前。** 首页上半部分是实时渲染的 3D 圆屏，屏幕内容跟随真实状态，不是宣传图。
2. **一条主线。** 搜索 → 选路线 → 骑行，都在一个导航栈里。其余（圆屏、地图、设置）用 sheet 打开，不打断主线。
3. **单色 + 状态色。** 界面只有墨色和纸色；颜色只用来表示状态（已连接、注意、危险），所以出现颜色就有含义。
4. **每屏一个决定性操作。** 开始导航、结束导航各占一个满宽胶囊按钮。
5. **不常用的收起来。** 网关、隐私、许可、演示导航、页面顺序都在「设置」里。

## 信息架构

| 位置 | 内容 |
| --- | --- |
| 首页 | 品牌标、设置齿轮、3D 圆屏、连接状态胶囊、搜索框“要去哪里？”、运动相机、离线地图、最近搜索 |
| 首页 · 搜索态 | 点搜索框后 3D 舞台收起，原地变成搜索页：结果、最近搜索、定位范围说明、取消 |
| 路线页 | 上半屏路线全览地图，下方卡片：目的地、候选路线、保存沿途地图；底部“开始导航” |
| 骑行页 | 圆屏实时镜像、剩余时间/路程/预计到达、连接状态四宫格；底部“结束导航”；不提供返回手势，避免误结束 |
| 我的圆屏（sheet） | 3D 圆屏、连接/断开、圆屏页面与亮度、运动相机、已连接设备的协议 |
| 设置（sheet） | 圆屏 · 地图与导航（离线地图、导航网关）· 隐私 · 许可与致谢 |

首次启动未配置网关时，首页在搜索框下方显示“接入导航服务”卡片。

## 色彩

所有颜色在 `App/Design/Theme.swift` 的 `Moto` 中定义，浅色/深色/高对比度自动切换。

| Token | 浅色 | 深色 | 用途 |
| --- | --- | --- | --- |
| `canvas` | `#F2F2EF` | `#09090A` | 页面底色 |
| `surface` | `#FFFFFF` | `#1C1C1E` | 卡片 |
| `raised` | `#E9E9E5` | `#2C2C2E` | 图标底、次要按钮 |
| `ink` | `#0E0E10` | `#F3F4EF` | 正文、主按钮、选中路线 |
| `inkSecondary` | `#6B6B70` | `#9D9DA2` | 说明文字 |
| `positive` | `#16924F` | `#69D494` | 已连接、顺畅 |
| `caution` | `#A97B00` | `#E6C84F` | 连接中、缓行、需处理 |
| `critical` | `#DC3128` | `#FF4B43` | 拥堵、结束导航 |

深色值与圆屏固件 `moto_nav_ui.cpp` 的 `kWhite`、`kGreen`、`kAmber`、`kRed` 一致，手机和车把是同一套颜色。

## 字体

- 系统字体（中文为苹方）。
- 需要一眼读取的数字（时长、距离、到达时间）用 `Font.motoNumeral`：SF Pro 加宽字形 + 等宽数字。
- 品牌字标 “Glimpse” 使用系统粗体和紧凑字距。
- 全部基于 Dynamic Type 文本样式；辅助功能大字号下，快捷键和指标改为纵向排列，3D 舞台缩小。

## 组件

| 组件 | 说明 |
| --- | --- |
| `MotoPrimaryButtonStyle` | 墨色实心胶囊，高 56，每屏最多一个 |
| `MotoCriticalButtonStyle` | 红色淡底胶囊（底层不透明），用于结束导航 |
| `MotoSecondaryButtonStyle` | `raised` 底胶囊 |
| `motoCard()` | `surface` 底、24 圆角、0.5 发丝描边 |
| `motoGlass(in:)` | iOS 26+ 用 Liquid Glass，更早系统用 `ultraThinMaterial` |
| `StatusLamp` | 状态灯；实时状态有呼吸光晕，开启“减弱动态效果”时静止 |
| `MotoRowIcon` | 设置行左侧的单色圆角方块图标 |
| `PlaceList` | 地点列表卡片，带发丝分隔线和按压高亮 |

## 3D 圆屏

`App/Design/DeviceStage.swift` 用 SceneKit 实时渲染微雪 ESP32-S3-Touch-AMOLED-1.75C 成品外壳。机身直径 55 mm、厚 15.05 mm，盖板直径 48.96 mm，AMOLED 发光区直径 43.76 mm。旋转曲面沿机身侧面连续收弧，玻璃黑边、后盖接缝、两颗侧键、五孔和 USB 防尘盖按产品照片还原。[原厂参考](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.75C/)

银色机身、切边、玻璃和软胶盖使用独立的材质参数。横向拖动可以看侧面和后盖，松手回到展示角度。屏幕用 `RoundFace` 把当前连接或导航状态绘制到 466 px 画布上。骑行页直接展示这块圆形画布。搜索设备时显示 “Waiting for phone”，发现设备并开始连接时显示 “Connecting”。

## 品牌

新标志是“圆屏边框 + 冲出边框的右转指示”：圆环是车把上的圆屏，箭头是它存在的意义——下一个路口。

- 几何唯一来源：`App/Design/MotoMarkGeometry.swift`（App 内 `MotoMark` 与图标生成共用）。
- App 图标（默认 / 深色 / 着色三种外观）、启动标志、`assets/brand/moto-gps-mark.svg`、
  `assets/brand/moto-gps-app-icon.svg` 都由脚本生成：

```sh
swiftc -O -parse-as-library platforms/ios/App/Design/MotoMarkGeometry.swift \
    scripts/ios/render_brand_assets.swift -o "$TMPDIR/render_brand_assets"
"$TMPDIR/render_brand_assets" "$PWD"
```

## 截图检查

`UITests/DesignSnapshotTests.swift` 离线截取全部主要页面（浅色、深色、辅助功能大字号），
使用 DEBUG 专用启动参数 `--moto-ui-fixture`、`--moto-ui-fixture-route`（济南演示路线，真实 OSM 几何），
不联网、不请求权限：

```sh
xcodebuild test -project MotoGPS.xcodeproj -scheme MotoGPS \
  -destination 'platform=iOS Simulator,name=iPhone 18 Pro' \
  -resultBundlePath /tmp/design.xcresult \
  -only-testing:MotoGPSUITests/DesignSnapshotTests
xcrun xcresulttool export attachments --path /tmp/design.xcresult --output-path /tmp/design-shots
```
