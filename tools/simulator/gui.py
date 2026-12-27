#!/usr/bin/env python3
"""STC8G 计算器固件模拟器 GUI。

加载已编译的 firmware.hex，在真实 8051 CPU 模拟器上运行固件，
用 Tkinter 画七段数码管与键盘。固件行为（按键、长按、上电/关机）
全部来自固件本身，GUI 只负责显示与按键注入。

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
     "x²", "exp", "10ˣ", "xʸ",
     "√", "ln", "log", "ʸ√x"],
    ["Fn", "X↔Y", "DROP", "ROLL",
     "CLX", "CLST", "INT", "FRAC",
     "ABS", "x!", "·", "·",
     "·", "·", "·", "·",
     "·", "·", "·", "·"],
]

# 七段位：bit0=a bit1=b bit2=c bit3=d bit4=e bit5=f bit6=g bit7=小数点
SEG_NAMES = "abcdefg"
DIGIT_W, DIGIT_H = 44, 76
THICK = 9
ON_COLOR = "#ff5030"
OFF_COLOR = "#2a1512"
BG_COLOR = "#101010"
DOT_R = 4.5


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
    """8 位七段显示：直接绘制 TM1638 的段字节。"""

    def __init__(self, master, digits=8):
        self.digits = digits
        self.segments = [0x00] * digits
        self.on = True
        w = digits * DIGIT_W + (digits - 1) * 10 + 14
        super().__init__(master, width=w, height=DIGIT_H + 16,
                         bg=BG_COLOR, highlightthickness=0)
        self._draw()

    def update_segments(self, segments, on=True):
        self.segments = list(segments[: self.digits])
        self.on = on
        self._draw()

    def _draw(self):
        self.delete("all")
        x0 = 7
        for i in range(self.digits):
            cx = x0 + DIGIT_W // 2 + i * (DIGIT_W + 10)
            cy = 8 + DIGIT_H // 2
            seg = self.segments[i] if i < len(self.segments) else 0
            if not self.on:
                seg = 0
            half_h = DIGIT_H / 2
            horiz_len = DIGIT_W - THICK * 1.2
            vert_len = half_h - THICK * 0.6
            centers = {
                "a": (cx, cy - half_h + THICK / 2),
                "g": (cx, cy),
                "d": (cx, cy + half_h - THICK / 2),
                "f": (cx - DIGIT_W / 2 + THICK / 2, cy - half_h / 2),
                "b": (cx + DIGIT_W / 2 - THICK / 2, cy - half_h / 2),
                "e": (cx - DIGIT_W / 2 + THICK / 2, cy + half_h / 2),
                "c": (cx + DIGIT_W / 2 - THICK / 2, cy + half_h / 2),
            }
            for j, name in enumerate(SEG_NAMES):
                pts = _seg_polygon(*centers[name],
                                    name in "agd", horiz_len if name in "agd" else vert_len,
                                    THICK)
                color = ON_COLOR if (seg >> j) & 1 else OFF_COLOR
                self.create_polygon(pts, fill=color, outline="")
            if seg & 0x80:
                self.create_oval(cx + DIGIT_W / 2 + 2, cy + half_h - 5,
                                 cx + DIGIT_W / 2 + 2 + 2 * DOT_R,
                                 cy + half_h - 5 + 2 * DOT_R,
                                 fill=ON_COLOR, outline="")
            else:
                self.create_oval(cx + DIGIT_W / 2 + 2, cy + half_h - 5,
                                 cx + DIGIT_W / 2 + 2 + 2 * DOT_R,
                                 cy + half_h - 5 + 2 * DOT_R,
                                 fill=OFF_COLOR, outline="")


class CalculatorApp(tk.Tk):
    def __init__(self, hex_path):
        super().__init__()
        self.title("STC8G 计算器模拟器")
        self.machine = Machine(hex_path)
        self.page = 0
        self._fn_press_wall = None
        self._build_ui()
        self.machine.start()
        self.after(30, self._refresh)
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    def _build_ui(self):
        self.config(bg="#222")
        self.display = SevenSegmentDisplay(self)
        self.display.pack(padx=12, pady=(12, 8))

        self.status = tk.Label(self, text="", fg="#888", bg="#222",
                               font=("Consolas", 9))
        self.status.pack()

        frame = tk.Frame(self, bg="#222")
        frame.pack(padx=12, pady=10)
        self.buttons = []
        for key_id in range(20):
            btn = tk.Button(frame, text=PAGE_LABELS[0][key_id], width=8,
                            height=2, font=("Consolas", 12),
                            activebackground="#446", relief=tk.RAISED,
                            bd=2)
            btn.grid(row=key_id // 4, column=key_id % 4, padx=3, pady=3)
            btn.bind("<ButtonPress-1>", self._make_press(key_id))
            btn.bind("<ButtonRelease-1>", self._make_release(key_id))
            self.buttons.append(btn)

        reset_btn = tk.Button(self, text="复位", width=10, height=1,
                              font=("Consolas", 11))
        reset_btn.pack(pady=(0, 10))
        reset_btn.bind("<ButtonPress-1>", lambda e: self._reset())

    def _make_press(self, key_id):
        def handler(_event):
            self.machine.key_down(key_id)
            if key_id == 0:  # Fn：松开时按时长决定是否切页
                import time as _time
                self._fn_press_wall = _time.monotonic()
        return handler

    def _make_release(self, key_id):
        def handler(_event):
            self.machine.key_up(key_id)
            if key_id == 0:
                import time as _time
                held_ms = (_time.monotonic() - self._fn_press_wall) * 1000.0 \
                    if self._fn_press_wall is not None else 0
                self._fn_press_wall = None
                if held_ms < 800:  # 短按切页；长按预览由固件处理，不切页
                    self.page = (self.page + 1) % 3
                    self._relayout()
            elif key_id != 3:
                # Fn 页一次性：执行完回 Page 0（与 main.c 一致）
                if self.page != 0:
                    self.page = 0
                    self._relayout()
        return handler

    def _relayout(self):
        for key_id, btn in enumerate(self.buttons):
            btn.config(text=PAGE_LABELS[self.page][key_id])

    def _reset(self):
        self.page = 0
        self._relayout()
        self.machine.reset()
        self.machine.start()

    def _refresh(self):
        segments, display_on, _brightness, powered, sim_ms, _instr = (
            self.machine.snapshot())
        self.display.update_segments(segments, on=display_on and powered)
        self.status.config(
            text=f"page {self.page}   {'上电' if powered else '断电'}   "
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
