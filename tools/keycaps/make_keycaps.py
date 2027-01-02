#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
"""生成计算器键帽纸（9mm × 9mm）的 PDF 打印文档。

版式：每个键帽纸 10×10 mm。
  - 主功能（Page 0）：居中大字
  - Fn 页 1 功能：左下角小字
  - Fn 页 2 功能：右下角小字
  - Fn 页功能用深灰色区分

用法: python3 tools/keycaps/make_keycaps.py [output.pdf]
"""
import sys
from reportlab.pdfgen import canvas
from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont

# ---------- 字体 ----------
# DejaVu Sans：数字/运算符/上标符号齐全；Sarasa Gothic SC：中文说明
pdfmetrics.registerFont(TTFont("DV", "/usr/share/fonts/TTF/DejaVuSans.ttf"))
pdfmetrics.registerFont(TTFont("DVB", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"))
pdfmetrics.registerFont(TTFont("CJK", "/usr/share/fonts/sarasa-gothic/Sarasa-Regular.ttc", subfontIndex=1))
pdfmetrics.registerFont(TTFont("CJK-Bold", "/usr/share/fonts/sarasa-gothic/Sarasa-Bold.ttc", subfontIndex=1))

# ---------- 键定义：(主功能, 主功能字号系数, Fn页1功能, Fn页2功能) ----------
# None 表示预留位（留空）
KEYS = [
    # 第 1 行
    ("Fn",  0.78, None,     None),      # Fn 键本身无 Fn 页功能
    ("EE",  0.78, "π",      "STO"),     # Fn 页 2 按主题分行（设计 02 §3.3）：
    ("±",   0.95, "e",      "RCL"),     #   行 1 STO/RCL/X↔Y，行 2 栈清除/移除，
    ("ON/←", 0.52, "C",     "X↔Y"),     #   行 3 SEED/RND/RNDI/预留，行 4 INT/FRAC/ABS/x!，
    # 第 2 行                              #   行 5 全部预留
    ("7",   1.00, "sin",    "CLX"),
    ("8",   1.00, "cos",    "CLST"),
    ("9",   1.00, "tan",    "DROP"),
    ("÷",   1.00, "DRG",    "ROLL"),
    # 第 3 行
    ("4",   1.00, "sin^{-1}",  "SEED"),
    ("5",   1.00, "cos^{-1}",  "RND"),
    ("6",   1.00, "tan^{-1}",  "RNDI"),
    ("×",   1.00, "1/x",    None),
    # 第 4 行
    ("1",   1.00, "x^2",     "INT"),
    ("2",   1.00, "e^x",     "FRAC"),
    ("3",   1.00, "10^x",    "ABS"),
    ("−",   1.00, "y^x",     "x!"),     # Y 的 X 次方（HP 写法 yˣ，字母与 RPN 顺序一致）
    # 第 5 行
    ("0",   1.00, "√x",     None),
    (".",   1.00, "ln",     None),
    ("↵",   1.50, "log",    None),      # Enter：↵（U+21B5）比 ⏎ 高；1.5 倍才够显眼
    ("+",   1.00, "^{x}√y",    None),    # X 次根号 Y（HP 写法 ˣ√y）
]

KEY = 10 * mm
GAP = 3 * mm
MARGIN = 15 * mm
MAIN_SIZE = 4.2 * mm     # F0 主功能（中间）
SUB_SIZE = 2.1 * mm      # F1 / F2 功能（下 / 上）
PAD = 0.8 * mm



def _rich_tokens(text):
    """把 'a^{bc}d^e' 切成 [(片段, 是否上标), ...]。^x 单字符上标，^{...} 多字符上标。"""
    out = []
    i = 0
    buf = ""
    while i < len(text):
        if text[i] == '^':
            if buf:
                out.append((buf, False)); buf = ""
            if i + 1 < len(text) and text[i + 1] == '{':
                j = text.index('}', i + 2)
                out.append((text[i + 2:j], True)); i = j + 1
            else:
                out.append((text[i + 1], True)); i += 2
        else:
            buf += text[i]; i += 1
    if buf:
        out.append((buf, False))
    return out


SUP_SCALE = 0.62
SUP_DY = 0.42      # 上标基线抬高（em）


def _draw_rich(c, text, font, size, x, baseline, color=(0, 0, 0)):
    """绘制含上标的文本，返回总宽度。"""
    c.setFillColorRGB(*color)
    cx_ = x
    for seg, sup in _rich_tokens(text):
        sz = size * SUP_SCALE if sup else size
        dy = size * SUP_DY if sup else 0
        c.setFont(font, sz)
        c.drawString(cx_, baseline + dy, seg)
        cx_ += pdfmetrics.stringWidth(seg, font, sz)
    return cx_ - x


def _rich_width(text, font, size):
    w = 0.0
    for seg, sup in _rich_tokens(text):
        w += pdfmetrics.stringWidth(seg, font, size * SUP_SCALE if sup else size)
    return w


# DejaVu Sans Bold 字形度量（从 TTF 读取，单位 em）
SQRT_TOP = 0.837       # √ 字形顶 yMax
SQRT_RIGHT = 0.669     # √ 字形右边界（advance 0.667）
SQRT_ADV = 0.667       # √ advance
CAP_H = 0.742          # 大写字母高度（O 的 yMax）


def draw_sqrt_bar(c, text, font, size, left, baseline, stroke_color=(0, 0, 0)):
    """在 √ 之后的内容上方画横线：高度 = √ 字形顶（0.837 em），
    左端从 √ 字形右上角起，右端到内容末尾。left 为 text 左边缘 x。"""
    if '√' not in text:
        return
    x_cursor = left
    after_w = 0.0
    found = False
    for seg, sup in _rich_tokens(text):
        sz = size * SUP_SCALE if sup else size
        if not found and '√' in seg:
            k = seg.index('√')
            x_cursor += pdfmetrics.stringWidth(seg[:k], font, sz) + SQRT_ADV * sz
            after_w += pdfmetrics.stringWidth(seg[k + 1:], font, sz)
            found = True
        elif not found:
            x_cursor += pdfmetrics.stringWidth(seg, font, sz)
        else:
            after_w += pdfmetrics.stringWidth(seg, font, sz)
    if not found:
        return
    lw = size * 0.082                     # ≈ 根号笔画粗细
    # 横线以中心线定位：让横线的上边缘与钩顶齐平（下移半个线宽）
    line_y = baseline + SQRT_TOP * size - lw / 2
    # 左端：根号右上角向左回退到字形右边界，再略压入笔画使融合
    x0_ = x_cursor - (SQRT_ADV - SQRT_RIGHT) * size - size * 0.03
    x1_ = x_cursor + after_w + size * 0.04
    c.setLineWidth(lw)
    c.setStrokeColorRGB(*stroke_color)
    c.line(x0_, line_y, x1_, line_y)


# 统一的小字字号：以最宽的单个 Fn 功能为准（F1/F2 各占一行）
def _unified_sub_size():
    avail = KEY - 2 * PAD
    worst = max(_rich_width(t, "DVB", SUB_SIZE) for _, _, a, b in KEYS for t in (a, b) if t)
    return SUB_SIZE * min(1.0, avail / worst) if worst > avail else SUB_SIZE

SUB_SIZE_UNIFIED = _unified_sub_size()


MAIN_DY = {"↵": -0.15 * mm}   # 个别主符号的垂直微调（↵ 按 600 dpi 渲染测得与右侧 + 的墨迹中心对齐）


def draw_key(c, x, y, main, scale, fn1, fn2):
    c.setLineWidth(0.25)
    c.setStrokeGray(0.5)
    c.rect(x, y, KEY, KEY, stroke=1, fill=0)

    # Fn 键反色：黑底白字
    invert = (main == "Fn")
    if invert:
        c.setFillColorRGB(0, 0, 0)
        c.rect(x, y, KEY, KEY, stroke=0, fill=1)

    cx = x + KEY / 2
    size = MAIN_SIZE * scale
    sub = SUB_SIZE_UNIFIED
    GRAY = (0, 0, 0)                      # F1/F2 小字全黑，打印清楚
    WHITE = (1, 1, 1)

    # 三行垂直布局：F2（上）/ F0（中）/ F1（下），各占固定区域（10 mm 高）：
    #   [0.0, 2.6] 下小字区   [2.6, 7.3] 主字区   [7.3, 10.0] 上小字区
    # 基线位置按字号和 cap 高（DejaVu ≈ 0.74 em）居中于各自区域
    dn_y = y + (2.6 * mm - sub * CAP_H) / 2
    cy = y + 2.6 * mm + (4.7 * mm - size * CAP_H) / 2
    up_y = y + 7.3 * mm + (2.7 * mm - sub * CAP_H) / 2

    # F0 主功能（↵ 的墨迹偏下且 1.5 倍已超出主字区：向上抬，借这把键上方空着的 Fn 页 2 位置）
    col = WHITE if invert else (0, 0, 0)
    w = _rich_width(main, "DVB", size)
    dy = MAIN_DY.get(main, 0)
    _draw_rich(c, main, "DVB", size, cx - w / 2, cy + dy, color=col)
    draw_sqrt_bar(c, main, "DVB", size, cx - w / 2, cy + dy, stroke_color=col)

    sub_col = (0.85, 0.85, 0.85) if invert else GRAY
    # F2 功能（上方）
    if fn2:
        w2 = _rich_width(fn2, "DVB", sub)
        _draw_rich(c, fn2, "DVB", sub, cx - w2 / 2, up_y, color=sub_col)
        draw_sqrt_bar(c, fn2, "DVB", sub, cx - w2 / 2, up_y, stroke_color=sub_col)
    # F1 功能（下方）
    if fn1:
        w1 = _rich_width(fn1, "DVB", sub)
        _draw_rich(c, fn1, "DVB", sub, cx - w1 / 2, dn_y, color=sub_col)
        draw_sqrt_bar(c, fn1, "DVB", sub, cx - w1 / 2, dn_y, stroke_color=sub_col)


def draw_sheet(c, title):
    w, h = A4
    c.setFont("CJK-Bold", 12)
    c.setFillColorRGB(0, 0, 0)
    c.drawString(MARGIN, h - MARGIN, title)
    c.setFont("CJK", 8.5)
    c.setFillColorRGB(0.3, 0.3, 0.3)
    c.drawString(MARGIN, h - MARGIN - 6 * mm,
                 "每格 10×10 mm，沿灰框剪开。中间 = 主页面；上方 = Fn 页 2；下方 = Fn 页 1。")
    c.drawString(MARGIN, h - MARGIN - 10 * mm,
                 "Fn 为一次性前缀键（Fn Fn 到页 2）。S4 短按 DEL（退格），长按 ≥0.8 s 关机。")
    # 校准线
    c.setLineWidth(0.4)
    c.setStrokeGray(0)
    c.line(MARGIN, h - MARGIN - 15 * mm, MARGIN + 50 * mm, h - MARGIN - 15 * mm)
    c.setFont("CJK", 6.5)
    c.drawRightString(MARGIN + 50 * mm, h - MARGIN - 19 * mm, "校准线 50 mm")
    c.setFont("CJK", 6.5)
    c.drawString(MARGIN + 53 * mm, h - MARGIN - 17.5 * mm, "打印后量此线，须为 50 mm（打印缩放设为 100% / 实际大小）")

    grid_w = 4 * KEY + 3 * GAP
    grid_h = 5 * KEY + 4 * GAP
    set_gap = 8 * mm
    total_w = 2 * grid_w + set_gap
    total_h = 2 * grid_h + set_gap
    x_left = (w - total_w) / 2
    top = h - MARGIN - 24 * mm                 # 说明文字下方
    y_bottom = MARGIN + 5 * mm
    # 垂直方向在 [MARGIN, top] 内居中
    y_bottom = MARGIN + max(0, (top - MARGIN - total_h) / 2)

    for set_idx in range(4):
        srow, scol = divmod(set_idx, 2)       # 0: 左上, 1: 右上, 2: 左下, 3: 右下
        bx = x_left + scol * (grid_w + set_gap)
        by = y_bottom + (1 - srow) * (grid_h + set_gap)
        for i, (main, scale, fn1, fn2) in enumerate(KEYS):
            row, col = divmod(i, 4)
            draw_key(c, bx + col * (KEY + GAP), by + (4 - row) * (KEY + GAP),
                     main, scale, fn1, fn2)


def main(out):
    c = canvas.Canvas(out, pagesize=A4)
    draw_sheet(c, "STC8G 计算器键帽纸 — 10 mm × 10 mm（一页 4 套）")
    c.save()
    print(f"written: {out}")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "keycaps.pdf")
