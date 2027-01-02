#!/usr/bin/env python3
"""STC8G 计算器固件模拟器 GUI。

加载已编译的 firmware.hex，在真实 8051 CPU 模拟器上运行固件，
用 Tkinter 画七段数码管与键盘。固件行为（按键、长按、上电/关机、切页）
全部来自固件本身，GUI 只负责显示与按键注入：键帽所在页直接读固件的
page 变量（main.c，经 .map 定位），不在 Python 里重复切页规则。

用法：
    python3 -m tools.simulator.gui [firmware.hex]
    python3 tools/simulator/gui.py [firmware.hex]
"""

import os
import sys
import tkinter as tk

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", ".."))

from tools.simulator.machine import Machine  # noqa: E402

DEFAULT_HEX = ".pio/build/STC8G1K17/firmware.hex"

# 三页键位标签（与 src/forth.c 的 key_bytes 一一对应，key_id 0..19）
PAGE_LABELS = [
    ["Fn", "EE", "±", "DEL",
     "7", "8", "9", "÷",
     "4", "5", "6", "×",
     "1", "2", "3", "−",
     "0", ".", "ENT", "+"],
    ["Fn", "π", "e", "C",
     "sin", "cos", "tan", "DRG",
     "asin", "acos", "atan", "1/x",
     "x²", "exp", "10ˣ", "yˣ",      # yˣ：Y 的 X 次方；ˣ√y：X 次根号 Y（字母 = 栈寄存器，HP 写法）
     "√", "ln", "log", "ˣ√y"],
    ["Fn", "STO", "RCL", "X↔Y",
     "CLX", "CLST", "DROP", "ROLL",
     "SEED", "RND", "RNDI", "·",
     "INT", "FRAC", "ABS", "x!",
     "·", "·", "·", "·"],
]

# 七段位：bit0=a bit1=b bit2=c bit3=d bit4=e bit5=f bit6=g bit7=小数点
ON_COLOR = "#ff5030"
OFF_COLOR = "#2a1512"
BG_COLOR = "#101010"

# 默认布局尺寸（与 minsize 的关系：minsize 略小于默认，缩小不破坏布局）
DEFAULT_W, DEFAULT_H = 488, 538
MIN_W, MIN_H = 440, 480
DISPLAY_ASPECT = 436 / 92  # 显示画布宽高比（按 8 位数码管排版）


def _seg_polygon(cx, cy, horizontal, length, thick):
    """以 (cx, cy) 为段中心返回六边形顶点。"""
    h = thick / 2
    if horizontal:
        return [cx - length / 2, cy, cx - length / 2 + h, cy - h,
                cx + length / 2 - h, cy - h, cx + length / 2, cy,
                cx + length / 2 - h, cy + h, cx - length / 2 + h, cy + h]
    return [cx, cy - length / 2, cx + h, cy - length / 2 + h,
            cx + h, cy + length / 2 - h, cx, cy + length / 2,
            cx - h, cy + length / 2 - h, cx - h, cy - length / 2 + h]


class SevenSegmentDisplay(tk.Canvas):
    """8 位七段显示：直接绘制 TM1638 的段字节，几何随画布尺寸缩放。"""

    def __init__(self, master, digits=8):
        self.digits = digits
        self.segments = [0x00] * digits
        self.on = True
        super().__init__(master, width=int(436), height=int(92),
                         bg=BG_COLOR, highlightthickness=0)
        self._draw()

    def set_size(self, width, height):
        """随窗口缩放：改画布尺寸并按新几何重绘。"""
        if self.winfo_width() == int(width) and self.winfo_height() == int(height):
            return
        self.config(width=int(width), height=int(height))
        self._draw()

    def update_segments(self, segments, on=True):
        self.segments = list(segments[: self.digits])
        self.on = on
        self._draw()

    def _draw(self):
        self.delete("all")
        w = max(self.winfo_width(), 40)
        h = max(self.winfo_height(), 30)
        pad_x = max(4, w * 0.02)
        pad_y = max(4, h * 0.08)
        pitch = (w - 2 * pad_x) / self.digits
        dig_w = pitch * 0.80
        dig_h = h - 2 * pad_y
        thick = max(2.0, dig_w * 0.22)
        half_h = dig_h / 2
        horiz_len = dig_w - thick * 1.2
        vert_len = half_h - thick * 0.6
        dot_r = max(2.0, thick * 0.5)
        for i in range(self.digits):
            cx = pad_x + pitch * (i + 0.5)
            cy = pad_y + dig_h / 2
            seg = self.segments[i] if i < len(self.segments) else 0
            if not self.on:
                seg = 0
            centers = {
                "a": (cx, cy - half_h + thick / 2),
                "g": (cx, cy),
                "d": (cx, cy + half_h - thick / 2),
                "f": (cx - dig_w / 2 + thick / 2, cy - half_h / 2),
                "b": (cx + dig_w / 2 - thick / 2, cy - half_h / 2),
                "e": (cx - dig_w / 2 + thick / 2, cy + half_h / 2),
                "c": (cx + dig_w / 2 - thick / 2, cy + half_h / 2),
            }
            for j, name in enumerate("abcdefg"):
                pts = _seg_polygon(*centers[name],
                                    name in "agd",
                                    horiz_len if name in "agd" else vert_len,
                                    thick)
                color = ON_COLOR if (seg >> j) & 1 else OFF_COLOR
                self.create_polygon(pts, fill=color, outline="")
            dot_x = cx + dig_w / 2 + thick * 0.5
            dot_y = cy + half_h - thick * 0.5
            self.create_oval(dot_x, dot_y, dot_x + 2 * dot_r, dot_y + 2 * dot_r,
                             fill=ON_COLOR if seg & 0x80 else OFF_COLOR,
                             outline="")


class CalculatorApp(tk.Tk):
    def __init__(self, hex_path):
        super().__init__()
        self.title("STC8G 计算器模拟器")
        self.geometry(f"{DEFAULT_W}x{DEFAULT_H}")
        self.minsize(MIN_W, MIN_H)  # 防止缩小到破坏布局
        self.machine = Machine(hex_path)
        self.page = 0
        # 固件 main.c 的 page（IRAM）；为 None 时键帽固定显示 Page 0（见 _firmware_page）
        self._page_addr = self.machine.iram_symbol("_page")
        self._last_size = (0, 0)  # 上次缩放时的窗口尺寸
        self._build_ui()
        self.update_idletasks()
        self._apply_size()  # 首帧即按实际窗口尺寸排版，避免先画 1x1
        self.machine.start()
        self.after(30, self._refresh)
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    def _build_ui(self):
        self.config(bg="#222")
        self.display = SevenSegmentDisplay(self)
        self.display.pack(padx=12, pady=(12, 8), fill="x")

        self.status = tk.Label(self, text="", fg="#888", bg="#222",
                               font=("Consolas", 9))
        self.status.pack()

        frame = tk.Frame(self, bg="#222")
        frame.pack(padx=12, pady=10, fill="both", expand=True)
        for r in range(5):
            frame.rowconfigure(r, weight=1)
        for c in range(4):
            frame.columnconfigure(c, weight=1)
        self.buttons = []
        for key_id in range(20):
            btn = tk.Button(frame, text=PAGE_LABELS[0][key_id], font=("Consolas", 12),
                            activebackground="#446", relief=tk.RAISED, bd=2)
            btn.grid(row=key_id // 4, column=key_id % 4, padx=3, pady=3,
                     sticky="nsew")
            btn.bind("<ButtonPress-1>", self._make_press(key_id))
            btn.bind("<ButtonRelease-1>", self._make_release(key_id))
            self.buttons.append(btn)

        reset_btn = tk.Button(self, text="复位", font=("Consolas", 11))
        reset_btn.pack(pady=(0, 10))
        reset_btn.bind("<ButtonPress-1>", lambda e: self._reset())
        self._reset_btn = reset_btn

    def _make_press(self, key_id):
        return lambda _event: self.machine.key_down(key_id)

    def _make_release(self, key_id):
        return lambda _event: self.machine.key_up(key_id)

    def _firmware_page(self, powered):
        """键帽所在页 = 固件 main.c 的 page 变量。

        切页（Fn 短按）、执行后回 Page 0（任何键，含 S4 的 DEL/C/FRAC/ROLL）、
        长按 Fn 不切页、关机复位归零等规则全部由固件实现，这里只读不算。
        旧版 GUI 在 Python 里按 key_id 自行扣算页，曾把键 3 排除在“回 Page 0”
        之外，导致 Fn 页按 C/FRAC 后键帽停留在 Fn 页而固件已回 Page 0。"""
        if not powered or self._page_addr is None:
            return 0
        return min(self.machine.cpu.iram[self._page_addr], 2)

    def _relayout(self):
        for key_id, btn in enumerate(self.buttons):
            btn.config(text=PAGE_LABELS[self.page][key_id])

    def _reset(self):
        self.machine.reset()
        self.machine.start()

    def _apply_size(self):
        """窗口尺寸变化时：数码管画布按宽高比缩放，按钮/状态字体随之缩放。"""
        w, h = self.winfo_width(), self.winfo_height()
        if w < 100 or h < 100 or (w, h) == self._last_size:
            return
        self._last_size = (w, h)
        # 数码管：占满可用宽度（减去 pack 的 padx），高度按宽高比
        disp_w = max(120, w - 24)
        self.display.set_size(disp_w, max(40, int(disp_w / DISPLAY_ASPECT)))
        # 字体按窗口宽度相对默认值的比例缩放（钳制 1.0..2.0）
        scale = min(2.0, max(1.0, w / DEFAULT_W))
        for btn in self.buttons:
            btn.configure(font=("Consolas", max(10, round(12 * scale))))
        self.status.configure(font=("Consolas", max(8, round(9 * scale))))
        self._reset_btn.configure(font=("Consolas", max(10, round(11 * scale))))

    def _refresh(self):
        self._apply_size()
        segments, display_on, _brightness, powered, sim_ms, _instr = (
            self.machine.snapshot())
        self.display.update_segments(segments, on=display_on and powered)
        page = self._firmware_page(powered)
        if page != self.page:
            self.page = page
            self._relayout()
        page_text = f"page {page}" if self._page_addr is not None else "page ?（缺 .map）"
        self.status.config(
            text=f"{page_text}   {'上电' if powered else '断电'}   "
                 f"sim {sim_ms} ms")
        self.after(30, self._refresh)

    def _on_close(self):
        self.machine.stop()
        self.destroy()


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    hex_path = argv[0] if argv else DEFAULT_HEX
    if not os.path.isfile(hex_path):
        print(f"找不到固件文件: {hex_path}", file=sys.stderr)
        print("请先编译固件：pio run", file=sys.stderr)
        return 2
    app = CalculatorApp(hex_path)
    app.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
