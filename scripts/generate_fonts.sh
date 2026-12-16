#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
symbols='建国路东三环中朝阳门外大街进入岛，第二出口已到达目的地前方拥堵缓行畅通偏航重新规划断网恢复直左右转掉头米公里分钟高速辅主道匝隧桥请保持车驶向终点当前路线热点在线离线获取定位无信号等待距下一动作打开手机应用正在建立连接成功选择'

cd "${repo_dir}"
symbols+="广通$(python3 -c 'import pathlib; print("".join(sorted(set(c for c in pathlib.Path("shared/demo_fixture/jinan_big_data_demo.hpp").read_text() if "\u3400" <= c <= "\u9fff"))))')"
symbols+="$(python3 -c 'print("".join(bytes([row, col]).decode("gb2312", "ignore") for row in range(176, 248) for col in range(161, 255)))')"
npx --yes lv_font_conv \
  --font third_party/lvgl/scripts/built_in_font/SourceHanSansSC-Normal.otf \
  --size 16 \
  --bpp 4 \
  --format lvgl \
  --no-compress \
  --range 0x20-0x7e \
  --symbols "${symbols}" \
  -o shared/nav_ui/assets/moto_font_nav_16.c
