> **语言 / Language:** 中文 · [English](README.en.md)

# Waveshare ESP32-S3-Touch-AMOLED-1.75C 固件

第一次烧录请看[微雪版 DIY 完整教程](../../docs/WAVESHARE_DIY_GUIDE.md)，
已安装后的操作见[功能说明书](../../docs/USER_MANUAL.md)。

只适用于 **1.75C**：CO5300 QSPI、CST9217、466×466、32 MB Flash、8 MB PSRAM。
使用 ESP-IDF **5.5.5**、BSP **3.0.0** 和根目录 LVGL 固定子模块。

## 编译，不会刷板

先按 Espressif 的安装说明准备并激活 ESP-IDF 5.5.5 环境，然后在仓库根目录执行：

```sh
git submodule update --init --recursive
idf.py -C platforms/esp32 set-target esp32s3
idf.py -C platforms/esp32 build
```

首次构建会下载 Component Manager 依赖，产物在 `platforms/esp32/build/`。
CMake 会在构建目录生成一份本机锁文件，将 LVGL 路径解析到仓库内的子模块。
仓库里的 `dependencies.lock` 保留相对路径和锁定版本，不会被构建工具重写。
不要手动修改 `managed_components` 来维持编译。

## 备份和刷写

刷写会替换原厂应用。先确认准确板型、USB 串口、Flash 容量与加密/安全启动状态，
自行保存原厂全片备份；备份可能包含设备凭证，**不要上传 GitHub**。
以下 PORT 是占位符，请换成实际 USB 串口；命令需要已激活 IDF 的 Python 环境。

```sh
python -m esptool --chip esp32s3 --port PORT flash_id
python -m esptool --chip esp32s3 --port PORT get_security_info
mkdir -p backups
# 仅限已确认 32 MB、未启用 Flash 加密/安全启动的开发板：
python -m esptool --chip esp32s3 --port PORT read_flash 0 0x2000000 backups/waveshare-original.bin
```

上述语法对应 ESP-IDF 5.5.5 环境中的 esptool 4.x。若自行使用 esptool 5.x，子命令
改为 `flash-id` / `get-security-info` / `read-flash`，以该版本 `--help` 为准。
安全状态、容量或型号不符时停止；备份文件应为 33,554,432 字节，并另存校验值。
备份成功且接受覆盖原厂固件后才执行：

```sh
idf.py -C platforms/esp32 -p PORT flash monitor
```

不需要 `erase-flash`；串口日志用 Ctrl+] 退出。只使用本机这次编译生成的 flash 参数，
不要套用其他板卡镜像偏移。首次使用在 iPhone 中完成系统蓝牙配对。

## 行为与限制

- 广播名称 `Glimpse`；iPhone 通过 BLE 提供定位、路线、场景与音乐状态。
- 开机黑白动画后进入连接页；连接成功后等待手机选路线，不把空路线画成 `0 m`。
- 在导航页快速横扫，或沿下方转向信息区慢慢横滑，可以循环切页。地图上慢拖平移，按住约 0.35 秒后上下拖动缩放、左右拖动旋转。双击可立即回中。松手后，停车 8 秒、骑行速度达到 6 km/h 时 2.5 秒恢复跟随。
- 跟随视图依速度、前方转弯距离和拥堵情况调整比例。配合 iOS 0.3.2 可浏览车身周围约 1.2 公里，手机按拖动方向补载道路并保留车身和前方路线周边的地图。
- 导航页下方显示设备电量百分比，闪电表示正在充电。关机后接入 USB 进入充电待机，8 秒后熄屏。点屏幕或短按 PWR 查看电量，持续按住约 1.2 秒进入导航。正常使用时长按约 3 秒关机。
- QMI8658 相对角速度辅助转向；行驶航向由手机定位锚定，不提供静止绝对北向。
- 使用 PSRAM 双缓冲和 CO5300 TE 同步降低撕裂；目标节拍不等于实测持续帧率保证。

关键引脚：QSPI D0–D3 为 GPIO4–7；SCLK38、CS12、RESET1、TE13；I2C SDA15/SCL14；
触摸 INT11/RESET2。不要把这些引脚当作可任意外接的空闲 GPIO。

上游：[微雪官方工程](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C)，
[Waveshare BSP](https://github.com/waveshareteam/Waveshare-ESP32-components)。
已知后台断连和路线问题见根目录 `docs/KNOWN_ISSUES.md`。构建成功不等于骑行验收通过。
