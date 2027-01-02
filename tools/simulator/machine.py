"""机器层：CPU + TM1638 + P3 口 + 电源锁存 + 键盘注入。

电源模型：P3.7 拉低即断电（固件的 power_off() 置位后死循环，
模拟器直接停 CPU）；断电时按 S4（键号 3）重新复位上电。
固件上电后会等 S4 松开再进主循环，GUI/脚本的按键释放自然满足。

时基：CPU 按机器周期推进 Timer2（921 周期 ≈ 1 ms），sim_ms 即
固件 io_millis() 的近似值；长按/空闲关机都以此为基准。
"""

from __future__ import annotations

import os
import re
import threading

from .cpu import CPU
from .hexloader import load_hex
from .tm1638 import TM1638, S4_KEY

P3, P3M1, P3M0 = 0xB0, 0xB1, 0xB2

# 段码 -> 字符（src/io.c seg_table 的逆映射；0x7D 既是 '6' 亦是 'G'，
# 数值显示为主，取 '6'；0x00 为空白）。bit7 小数点单独处理。
_SEG_CHAR = {
    0x3F: "0", 0x06: "1", 0x5B: "2", 0x4F: "3", 0x66: "4",
    0x6D: "5", 0x7D: "6", 0x07: "7", 0x7F: "8", 0x6F: "9",
    0x40: "-", 0x77: "A", 0x79: "E", 0x71: "F", 0x50: "R",
    0x39: "C", 0x5E: "d", 0x7C: "b",
}


def decode_segments(segments) -> str:
    """把 TM1638 的 8 个段字节解码为显示字符串（空白用空格）。"""
    out = []
    for seg in segments:
        ch = _SEG_CHAR.get(seg & 0x7F, " ")
        out.append(ch)
        if seg & 0x80:
            out.append(".")
    return "".join(out)


def map_symbols(map_path: str) -> dict:
    """解析 sdld 生成的 .map，返回 {全局符号: (区域名, 地址)}。

    区域名如 CSEG/XSEG/DSEG；只有全局符号（static 变量不在 map 中）。"""
    symbols: dict = {}
    area = None
    with open(map_path, encoding="utf-8") as fh:
        for line in fh:
            head = re.match(r"^([A-Z]+)\s+([0-9A-F]{8})\s+[0-9A-F]{8}\s*=", line)
            if head:
                area = head.group(1)
                continue
            sym = re.match(r"^\s+([0-9A-F]{8})\s+(\S+)\s+(\S+)\s*$", line)
            if sym and area:
                symbols[sym.group(2)] = (area, int(sym.group(1), 16))
    return symbols


class Machine:
    def __init__(self, hex_path: str):
        code, _start = load_hex(hex_path)
        self.hex_path = hex_path
        self._symbols = None                 # .map 符号表，首次查询时加载
        self.cpu = CPU(code, peripherals=self)
        self.tm1638 = TM1638()
        self._p3_latch = 0xFF
        self._pwr_armed = False  # io_init 把 P3.7 由低拉高后才武装断电检测
        self._pressed: set[int] = set()
        self._s4_down = False
        self.powered = True
        self._thread: threading.Thread | None = None
        self._lock = threading.Lock()

    # ------------------------------------------------------------------
    # 复位 / 电源
    # ------------------------------------------------------------------
    def reset(self) -> None:
        # 先停运行线程再清状态：_run_loop 的节流锚点（start_wall/start_sim）
        # 是线程启动时捕获的，复位后 sim_ms 归零而锚点仍在旧时间上，
        # ahead 长期为负、线程永不 sleep 空转抢占 CPU（GUI 卡顿）。
        # 停掉旧线程后由 start() 起新线程、锚点重新对齐墙钟。
        self.stop()
        self.cpu.reset()
        self.tm1638.reset()
        self._p3_latch = 0xFF
        self._pwr_armed = False
        self._pressed = set()
        self._s4_down = False
        self.powered = True
        self.cpu.stop_requested = False

    def _power_off(self) -> None:
        self.powered = False
        self.cpu.stop_requested = True

    def _power_on(self) -> None:
        """断电时 S4 按下：复位上电（CPU 线程若仍存活会自动恢复）。"""
        self.reset()
        self.start()

    def start(self) -> None:
        with self._lock:
            if self._thread is not None and self._thread.is_alive():
                self.cpu.stop_requested = False
                return
            self.cpu.stop_requested = False
            self._thread = threading.Thread(target=self._run_loop, daemon=True)
            self._thread.start()

    def stop(self) -> None:
        self.cpu.stop_requested = True
        if self._thread is not None:
            self._thread.join(timeout=2.0)
            self._thread = None

    def _run_loop(self) -> None:
        # 节流：让 sim_ms 与墙钟同步（按键按住时长对应模拟毫秒，
        # 否则纯速跑会使任何按住都被判定为长按）。
        import time as _time
        start_wall = _time.monotonic()
        start_sim = self.cpu.sim_ms
        while self.powered and not self.cpu.stop_requested:
            self.cpu.run_batch(1024)
            expected = start_sim + ( _time.monotonic() - start_wall) * 1000.0
            ahead = self.cpu.sim_ms - expected
            if ahead > 0.5:
                _time.sleep(ahead / 1000.0)

    # ------------------------------------------------------------------
    # SFR 钩子（仅 P3；其余返回 None/False 交给 CPU 默认存储）
    # ------------------------------------------------------------------
    def read_sfr(self, addr: int):
        if addr != P3:
            return None
        v = self._p3_latch
        # P3.2：输入模式（P3M0/P3M1 的 bit2 均为 0）时读外部电平：
        # 上拉为 1，S4 按下为 0；输出模式读锁存值。
        if not ((self.cpu.sfr[P3M0] >> 2) & 1) and not ((self.cpu.sfr[P3M1] >> 2) & 1):
            v = (v & ~(1 << 2)) | (0 if self._s4_down else (1 << 2))
        if self.tm1638.dio_driven:
            v = (v & ~(1 << 4)) | (self.tm1638.dio_level << 4)
        return v

    def write_sfr(self, addr: int, val: int) -> bool:
        if addr != P3:
            return False
        was_on = bool(self._p3_latch & 0x80)
        self._p3_latch = val & 0xFF
        self.tm1638.set_pin(
            stb=(val >> 6) & 1, clk=(val >> 5) & 1, dio=(val >> 4) & 1)
        now_on = bool(val & 0x80)
        if now_on:
            self._pwr_armed = True
        # 只在 EA 已置位（io_enable_interrupts 之后）才把 P3.7 下降沿
        # 当断电：GSINIT 清零 SFR 区时会把 P3 写 0，属正常上电过程。
        if was_on and not now_on and self._pwr_armed and self.cpu.ea:
            self._power_off()
        return True

    # ------------------------------------------------------------------
    # 按键注入
    # ------------------------------------------------------------------
    def key_down(self, key_id: int) -> None:
        if key_id == S4_KEY:
            self._s4_down = True
            if not self.powered:
                self._power_on()
            return
        self._pressed.add(key_id)
        self.tm1638.set_pressed(self._pressed)

    def key_up(self, key_id: int) -> None:
        if key_id == S4_KEY:
            self._s4_down = False
            return
        self._pressed.discard(key_id)
        self.tm1638.set_pressed(self._pressed)

    def press(self, key_id: int, hold_ms: int = 120, gap_ms: int = 60) -> None:
        """无 GUI 模式：按住 hold_ms（模拟毫秒），松开后等 gap_ms。"""
        self.key_down(key_id)
        self.run_until_ms(self.cpu.sim_ms + hold_ms)
        self.key_up(key_id)
        self.run_until_ms(self.cpu.sim_ms + gap_ms)

    # ------------------------------------------------------------------
    # 运行控制 / 状态快照
    # ------------------------------------------------------------------
    def run_until_ms(self, target_ms: int) -> None:
        # 同步运行模式：先停后台线程，避免两条线程并发执行 CPU。
        self.stop()
        self.cpu.stop_requested = False
        while self.powered and self.cpu.sim_ms < target_ms:
            self.cpu.run_batch(1024)

    def display_text(self) -> str:
        if not self.powered:
            return " " * 8
        return decode_segments(self.tm1638.segments)

    def iram_symbol(self, name: str):
        """固件全局变量（IRAM，DSEG/ISEG）的地址；.map 缺失或符号不存在返回 None。
        地址来自 firmware.hex 旁的 firmware.map，不写死链接布局。"""
        if self._symbols is None:
            map_path = os.path.splitext(self.hex_path)[0] + ".map"
            self._symbols = map_symbols(map_path) if os.path.isfile(map_path) else {}
        found = self._symbols.get(name)
        if found is None or found[0] not in ("DSEG", "ISEG"):
            return None
        return found[1]

    def snapshot(self):
        return (
            tuple(self.tm1638.segments),
            self.tm1638.display_on,
            self.tm1638.brightness,
            self.powered,
            self.cpu.sim_ms,
            self.cpu.instr_count,
        )
