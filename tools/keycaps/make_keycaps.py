#!/usr/bin/env python3
"""生成计算器键帽纸（9mm × 9mm）的 PDF 打印文档。

版式：每个键帽纸 9×9 mm。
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
    ("EE",  0.78, "π",      "⇄"),
    ("±",   0.95, "e",      "DROP"),
    ("ON/←", 0.52, "C",     "ROLL"),
    # 第 2 行
    ("7",   1.00, "sin",    "CLX"),
    ("8",   1.00, "cos",    "CLST"),
    ("9",   1.00, "tan",    "INT"),
    ("÷",   1.00, "DRG",    "FRAC"),
    # 第 3 行
    ("4",   1.00, "sin⁻¹",  "ABS"),
    ("5",   1.00, "cos⁻¹",  "x!"),
    ("6",   1.00, "tan⁻¹",  None),
    ("×",   1.00, "1/x",    None),
    # 第 4 行
    ("1",   1.00, "x²",     None),
    ("2",   1.00, "eˣ",     None),
    ("3",   1.00, "10ˣ",    None),
    ("−",   1.00, "xʸ",     None),
    # 第 5 行
    ("0",   1.00, "√x",     None),
    (".",   1.00, "ln",     None),
    ("⏎",   0.85, "log",    None),      # Enter
    ("+",   1.00, "ʸ√x",    None),
]

KEY = 9 * mm
GAP = 3 * mm
MARGIN = 15 * mm
MAIN_SIZE = 5.0 * mm
SUB_SIZE = 2.1 * mm
PAD = 0.8 * mm

# 统一的小字字号：以最宽的 (fn1, fn2) 并排组合为准，所有键共用同一字号
def _unified_sub_size():
    avail = KEY - 2 * PAD - 0.6 * mm          # 两段之间留 0.6 mm
    worst = 0.0
    for _, _, a, b in KEYS:
        if a and b:
            worst = max(worst, pdfmetrics.stringWidth(a, "DVB", SUB_SIZE)
                               + pdfmetrics.stringWidth(b, "DVB", SUB_SIZE))
    return SUB_SIZE * min(1.0, avail / worst) if worst > avail else SUB_SIZE

SUB_SIZE_UNIFIED = _unified_sub_size()


def draw_key(c, x, y, main, scale, fn1, fn2):
    c.setLineWidth(0.25)
    c.setStrokeGray(0.5)
    c.rect(x, y, KEY, KEY, stroke=1, fill=0)

    has_sub = fn1 is not None or fn2 is not None
    # 主功能：有小字时略上移
    cy = y + KEY / 2 - MAIN_SIZE * 0.36 + (0.9 * mm if has_sub else 0)
    c.setFillColorRGB(0, 0, 0)
    c.setFont("DVB", MAIN_SIZE * scale)
    c.drawCentredString(x + KEY / 2, cy, main)

    # Fn 页小字（深灰），全部键统一字号：取所有左右并排组合中最宽者所需的字号
    c.setFillColorRGB(0.30, 0.30, 0.30)
    c.setFont("DVB", SUB_SIZE_UNIFIED)
    if fn1:
        c.drawString(x + PAD, y + PAD, fn1)
    if fn2:
        c.drawRightString(x + KEY - PAD, y + PAD, fn2)


def draw_sheet(c, title):
    w, h = A4
    c.setFont("CJK-Bold", 12)
    c.setFillColorRGB(0, 0, 0)
    c.drawString(MARGIN, h - MARGIN, title)
    c.setFont("CJK", 8.5)
    c.setFillColorRGB(0.3, 0.3, 0.3)
    c.drawString(MARGIN, h - MARGIN - 6 * mm,
                 "每格 9×9 mm，沿灰框剪开。黑色大字 = 主页面；左下小字 = Fn 页 1；右下小字 = Fn 页 2。"
                 "Fn 为一次性前缀键（Fn Fn 到页 2）。S4 短按 DEL，长按关机。")
    # 校准线
    c.setLineWidth(0.4)
    c.setStrokeGray(0)
    c.line(MARGIN, h - MARGIN - 12 * mm, MARGIN + 50 * mm, h - MARGIN - 12 * mm)
    c.setFont("CJK", 6.5)
    c.drawRightString(MARGIN + 50 * mm, h - MARGIN - 16 * mm, "校准线 50 mm")
    c.setFont("CJK", 6.5)
    c.drawString(MARGIN + 53 * mm, h - MARGIN - 14.5 * mm, "打印后量此线，须为 50 mm（打印缩放设为 100% / 实际大小）")

    grid_w = 4 * KEY + 3 * GAP
    x0 = (w - grid_w) / 2
    y0 = h - MARGIN - 24 * mm - 5 * KEY - 4 * GAP

    for i, (main, scale, fn1, fn2) in enumerate(KEYS):
        row, col = divmod(i, 4)
        x = x0 + col * (KEY + GAP)
        y = y0 + (4 - row) * (KEY + GAP)
        draw_key(c, x, y, main, scale, fn1, fn2)


def main(out):
    c = canvas.Canvas(out, pagesize=A4)
    draw_sheet(c, "STC8G 计算器键帽纸 — 9 mm × 9 mm")
    c.showPage()
    draw_sheet(c, "STC8G 计算器键帽纸 — 备用")
    c.save()
    print(f"written: {out}")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "keycaps.pdf")
