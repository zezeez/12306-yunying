#!/usr/bin/env python3
"""从浅色 main.qss 生成暗色变体 main-dark.qss（#12 暗色模式）。

原理：QSS 不支持变量，且同一颜色在不同声明角色下语义不同（#FFFFFF 既是
卡片背景也是高亮文字）。因此按“声明属性 → 颜色角色”分发映射：
  background*/alternate-background-color/selection-background-color/gridline-color → BG_MAP
  color/selection-color/placeholder-text-color → FG_MAP
  border* → BORDER_MAP
生成结果入库为 resources/qss/main-dark.qss（qrc 别名 main-dark.qss），
由 app::theme::applyTheme 按用户选择加载；浅色 main.qss 与全部门禁保持不动。

用法：python scripts/generate_dark_qss.py [--check]
  --check：重新生成并与现有 main-dark.qss 对比，不一致则退出码 1。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LIGHT = ROOT / "resources/qss/main.qss"
DARK = ROOT / "resources/qss/main-dark.qss"

# ---------------- 背景（浅色表面 → 暗色表面） ----------------
BG_MAP = {
    "#FFFFFF": "#1F2933",  # 卡片/输入底
    "#F7F9FC": "#171D26",  # 页面底
    "#F6F9FC": "#1A212B",  # 斑马行
    "#F1F5FA": "#1B222D",  # 查询条
    "#FAF0EE": "#272230",  # 标题栏衔接渐变的左端暖粉（暗色取同位置的暖紫黑）
    # 渐变预设的暗色变体：每项对应浅色端一对 stop 的同位置暗色。
    "#E9F1FB": "#202838",  # bluecyan 左
    "#E4F5F4": "#1D3138",  # bluecyan 右
    "#FDF0E0": "#302818",  # sunset 左
    "#FAE4E4": "#332020",  # sunset 右
    "#E9F6EC": "#1B3025",  # mint 左
    "#E4F4F0": "#1D3330",  # mint 右
    "#F2EDFA": "#262236",  # lavender 左
    "#EBEFFA": "#212538",  # lavender 右
    "#EDF3F9": "#212A35",  # 停靠标题/导航条
    "#E7ECF1": "#2C3845",  # 禁用底（与卡片 #1F2933 拉开层次，禁用框不再融进背景）
    "#EAF3FC": "#1D2E3D",  # 浅蓝信息底
    "#D7EAFB": "#24384C",  # 悬停浅蓝
    "#FEF2F2": "#331F1E",  # 错误浅底
    "#FFFBEB": "#332A10",  # 警告浅底
    "#ECFDF5": "#14301F",  # 成功浅底
    "#F2F8FE": "#1C2735",
    "#F4F9FF": "#1C2735",
    "#FBFDFF": "#1C2735",
    "#F7F9FB": "#1C242E",  # 摘要底
    "#E2EDF7": "#223242",
    "#E6ECF2": "#232B35",
    "#BBD8F2": "#2A4056",  # 选中浅蓝底
    "#C7DCF0": "#26405A",
    "#B0E0E6": "#35485A",  # 分隔条
    "#C3DEF6": "#253C52",
    "#CFE3F7": "#253C52",
    "#C9D6E2": "#3A4757",
    "#D79A9A": "#6E3A38",
    "#EEB9B9": "#8C4A47",
    "#FECACA": "#7A3D3B",
    "#FDE68A": "#4A3D12",
    "#A7F3D0": "#1F4A38",
    "#FEF3C7": "#3A3215",
    "#1F2937": "#10161E",  # Toast 深底更深
    "#B91C1C": "#5E1414",  # 错误实底
    "#991B1B": "#4E1717",
    "#7F1D1D": "#421313",
    "#154D7D": "#2C5170",
    "#A9BACB": "#46576B",  # 禁用描边（可见但弱于可用态 #4A5B6E 在卡片上的观感）
    "#DC2626": "#7A1F1F",
    "#EDF3F9": "#212A35",
    "#E3E8EF": "#232B35",  # 分隔条/把柄底
    "#DCE5EE": "#28323D",  # 禁用主按钮底
    "#9CC3E8": "#2E5A85",  # 分隔把柄悬停高亮
}

# ---------------- 前景（浅色文字 → 暗色文字） ----------------
FG_MAP = {
    "#FFFFFF": "#FFFFFF",  # 深底上的白字保持白
    "#274B6D": "#C9D6E4",  # 正文
    "#123B6D": "#DCE6F2",  # 标题
    "#16568C": "#8FC1EE",  # 输入字
    "#5B6B7C": "#8A97A8",  # 弱提示/禁用字
    "#5F6F80": "#8A97A8",
    "#5A6B7C": "#8A97A8",
    "#52657C": "#8A97A8",
    "#0D3E68": "#A9C4E0",
    "#10263A": "#D0DBE6",
    "#374151": "#C3CCD7",
    "#6B7280": "#98A2B0",
    "#475569": "#A5B1C0",
    "#B91C1C": "#F28B82",  # 错误字（暗底可读）
    "#DC2626": "#EF5350",
    "#991B1B": "#F1A8A0",
    "#7F1D1D": "#F1A8A0",
    "#065F46": "#5BD39B",
    "#15803D": "#63D68F",
    "#177235": "#6BD79A",
    "#92400E": "#F5C15C",
    "#B45309": "#E8B04B",
    "#78350F": "#D9A441",
    "#1F6FB2": "#6FA8DC",  # 品牌蓝字
    "#2470B3": "#7FB3E8",
    "#154D7D": "#9FC5EC",
    "#1A5E99": "#8FC1EE",
    "#10263A": "#D0DBE6",
    "#0D185B": "#10161E",  # 勾选对勾压亮蓝底，保持深色
    "#8EBDE4": "#7FB3E8",
    "#8A97A8": "#8A97A8",
}

# ---------------- 边框 ----------------
BORDER_MAP = {
    "#DCE6EF": "#2C3742",
    "#E3E8EF": "#2A343F",
    "#748CA6": "#4A5B6E",  # 输入描边
    "#C9D6E2": "#3A4757",
    "#C3D0DC": "#3E4C5C",
    "#D7E1EA": "#2E3945",
    "#DCE5EE": "#2C3742",
    "#66A9DE": "#3E86C8",
    "#B91C1C": "#A83A3A",
    "#991B1B": "#8C3A3A",
    "#7F1D1D": "#8C3A3A",
    "#1F6FB2": "#3E86C8",
    "#0A1B2B": "#8FC1EE",  # 主按钮焦点外环（暗色用高对比浅蓝）
    "#2470B3": "#4A90D9",
    "#1A5E99": "#3D7FC0",
    "#154D7D": "#2C5170",
    "#A9BACB": "#46576B",  # 禁用描边（可见但弱于可用态 #4A5B6E 在卡片上的观感）
    "#FDE68A": "#8A6D1A",
    "#EEB9B9": "#8C4A47",
    "#FECACA": "#8C4A47",
    "#BBD8F2": "#3A556E",
    "#748CA6": "#4A5B6E",
}

# selection-background-color 与 selection-color 分开处理
SELECTION_BG_MAP = {
    "#1F6FB2": "#2E6CA8",
    "#2470B3": "#2E6CA8",
    "#36A6FF": "#2E6CA8",
    "#BBD8F2": "#2A4056",
    "#D7EAFB": "#24384C",
    "#FEF2F2": "#5E1414",
}
SELECTION_FG_MAP = {
    "#FFFFFF": "#FFFFFF",
    "#10263A": "#E6EDF4",
    "#123B6D": "#E6EDF4",
    "#B91C1C": "#F28B82",
}

# ---------------- 资源（url） ----------------
# 深灰小三角图标在暗底上对比不足（上下步进/下拉箭头几乎看不清），
# 生成暗色时换成浅色 SVG 版本；浅色 main.qss 保持原图不动。
DARK_URL_MAP = {
    ":/icon/images/arrow_drop_up@14px.png": ":/icon/images/arrow_drop_up_dark.svg",
    ":/icon/images/arrow_drop_down@14px.png": ":/icon/images/arrow_drop_down_dark.svg",
    ":/icon/images/arrow_drop_up_disabled.svg": ":/icon/images/arrow_drop_up_disabled_dark.svg",
    ":/icon/images/arrow_drop_down_disabled.svg": ":/icon/images/arrow_drop_down_disabled_dark.svg",
}

PROP_DISPATCH = {
    "background": BG_MAP,
    "background-color": BG_MAP,
    "alternate-background-color": BG_MAP,
    "selection-background-color": SELECTION_BG_MAP,
    "gridline-color": {"#E5E7EB": "#3A4552", "#E6ECF2": "#2C3742"},
    "color": FG_MAP,
    "selection-color": SELECTION_FG_MAP,
    "placeholder-text-color": FG_MAP,
    "border": BORDER_MAP,
    "border-top": BORDER_MAP,
    "border-bottom": BORDER_MAP,
    "border-left": BORDER_MAP,
    "border-right": BORDER_MAP,
    "border-color": BORDER_MAP,
}


def map_declaration(match: re.Match) -> str:
    prop = match.group(1)
    value = match.group(2)
    table = PROP_DISPATCH.get(prop)
    if table is None:
        return match.group(0)

    def repl(cm: re.Match) -> str:
        color = cm.group(0).upper()
        mapped = table.get(color, cm.group(0))
        return mapped

    new_value = re.sub(r"#[0-9A-Fa-f]{6}", repl, value)
    return f"{prop}: {new_value};"


def generate() -> str:
    text = LIGHT.read_text(encoding="utf-8")
    text = re.sub(r"([a-z-]+)\s*:\s*([^;{}]*);", map_declaration, text)
    for light_url, dark_url in DARK_URL_MAP.items():
        text = text.replace(light_url, dark_url)
    # 头部说明替换为暗色令牌注释
    header = re.compile(r"^/\*.*?\*/", re.S)
    dark_header = """/* 云映暗色主题：由 scripts/generate_dark_qss.py 从浅色 main.qss 生成
   （按声明属性区分前景/背景/边框映射，勿手改；改浅色后重跑脚本再生）。
   深色令牌：页面底 #171D26 / 卡片 #1F2933 / 正文 #C9D6E4 / 弱提示 #8A97A8
   错误字 #F28B82 / 成功字 #5BD39B / 品牌蓝 #6FA8DC / 选中底 #2E6CA8 */"""
    text = header.sub(dark_header, text, count=1)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="生成暗色 main-dark.qss")
    ap.add_argument("--check", action="store_true", help="只校验生成结果与现文件一致")
    args = ap.parse_args()
    dark = generate()
    if args.check:
        if not DARK.exists():
            print("main-dark.qss 不存在，请先生成", file=sys.stderr)
            return 1
        if DARK.read_text(encoding="utf-8") != dark:
            print("main-dark.qss 与当前 main.qss 生成结果不一致，请重跑生成", file=sys.stderr)
            return 1
        print("OK: main-dark.qss 与浅色 main.qss 保持同步")
        return 0
    DARK.write_text(dark, encoding="utf-8")
    print(f"OK: 已生成 {DARK}（{len(dark.splitlines())} 行）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
