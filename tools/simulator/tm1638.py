"""TM1638 外设模型：位操作时序、段缓冲、键盘矩阵。

协议（与 src/io.c 的驱动一一对应）:
- STB 拉低开始一帧；CLK 上升沿锁存 DIO（LSB 先行）；
- 首字节为命令：0x40 数据命令（固定地址）、0xC0|addr 地址命令
  （addr = i<<1，i 为段号 0=a..6=g、7=小数点，见 io.c 的
  `tm1638_write_data(i << 1, ...)`）、0x80|ctrl 显示控制
  （bit3 开/关，bits0-2 亮度）、0x42 读键盘命令；
- 0x40 之后收到的字节是位平面：数据 bit (7-j) 表示第 j 个
  数码管的当前段是否点亮；段字节由 8 个位平面合成。
- 读键盘：0x42 之后，DIO 由芯片驱动，固件在 CLK 拉低后采样、
  拉高后芯片送下一位，共 4 字节。

键盘编码与 src/io.c 的 io_key() 逆向一致：字节 i 的 bit(2-col)
和 bit(6-col) 合成 col 列的两个键，键号 = col*8 + i*2 (+1)。
S4 不走 TM1638，由机器层经 P3.2 单独处理（键号 3）。
"""

from __future__ import annotations

S4_KEY = 3


class TM1638:
    def __init__(self) -> None:
        self.reset()

    def reset(self) -> None:
        self._planes = [0x00] * 8            # 8 个段的位平面（bit (7-j) = 数码管 j）
        self.display_on = False
        self.brightness = 0
        self._stb = 1
        self._clk = 1
        self._dio_in = False                 # True 时 DIO 由芯片驱动
        self._dio_level = 1
        self._rx_shift = 0
        self._rx_bits = 0
        self._expect_cmd = True
        self._seg = 0                        # 当前写入的段号 0..7
        self._kbd_bytes = [0x00] * 4
        self._kbd_byte_idx = 0
        self._kbd_bit_idx = 0
        self.pressed: set[int] = set()       # 当前按下的键号（不含 S4）

    @property
    def segments(self) -> list[int]:
        """由位平面合成的 8 个数码管段字节（j=0 左起，bit7 = 小数点）。"""
        out = []
        for j in range(8):
            byte = 0
            for seg in range(8):
                if (self._planes[seg] >> (7 - j)) & 1:
                    byte |= 1 << seg
            out.append(byte)
        return out

    # ------------------------------------------------------------------
    # 键盘
    # ------------------------------------------------------------------
    def set_pressed(self, key_ids) -> None:
        self.pressed = {k for k in key_ids if k != S4_KEY}
        self._rebuild_kbd_bytes()

    def _rebuild_kbd_bytes(self) -> None:
        kbd = [0x00] * 4
        for key in self.pressed:
            if not (0 <= key < 24):
                continue
            byte_idx = (key % 8) // 2
            col = key // 8
            sub = key % 2
            bit = (2 - col) if sub == 0 else (6 - col)
            kbd[byte_idx] |= 1 << bit
        self._kbd_bytes = kbd

    @property
    def dio_driven(self) -> bool:
        return self._dio_in

    @property
    def dio_level(self) -> int:
        return self._dio_level

    # ------------------------------------------------------------------
    # 引脚
    # ------------------------------------------------------------------
    def set_pin(self, stb: int, clk: int, dio: int) -> None:
        """由机器层在 P3 写入后调用，传入新的 STB/CLK/DIO 电平。"""
        stb, clk, dio = 1 if stb else 0, 1 if clk else 0, 1 if dio else 0
        if stb != self._stb:
            if stb == 0:                      # STB 下降沿：新帧
                self._expect_cmd = True
                self._rx_shift = 0
                self._rx_bits = 0
                self._dio_in = False
            else:                             # STB 上升沿：帧结束
                self._dio_in = False
                self._rx_bits = 0
                self._rx_shift = 0
            self._stb = stb
        if clk != self._clk:
            if clk == 1 and self._stb == 0:   # CLK 上升沿
                if self._dio_in:
                    self._kbd_bit_idx += 1
                    if self._kbd_bit_idx >= 8:
                        self._kbd_bit_idx = 0
                        self._kbd_byte_idx += 1
                        if self._kbd_byte_idx >= 4:
                            self._dio_in = False
                            self._dio_level = 1
                        else:
                            self._dio_level = (self._kbd_bytes[self._kbd_byte_idx] >> 0) & 1
                else:
                    self._rx_shift |= dio << self._rx_bits
                    self._rx_bits += 1
                    if self._rx_bits == 8:
                        self._receive_byte(self._rx_shift & 0xFF)
                        self._rx_shift = 0
                        self._rx_bits = 0
            elif clk == 0 and self._stb == 0 and self._dio_in:
                # CLK 下降沿：送出当前位（固件在 CLK 低电平期间采样）
                if self._kbd_byte_idx < 4:
                    self._dio_level = (self._kbd_bytes[self._kbd_byte_idx] >> self._kbd_bit_idx) & 1
            self._clk = clk

    def _receive_byte(self, byte: int) -> None:
        if self._expect_cmd:
            self._expect_cmd = False
            if byte == 0x42:                # 读键盘（先于 0x40..0x47 数据命令判断）
                self._dio_in = True
                self._kbd_byte_idx = 0
                self._kbd_bit_idx = 0
                self._dio_level = (self._kbd_bytes[0] >> 0) & 1
            elif 0x40 <= byte <= 0x47:      # 数据命令（本固件只用 0x40）
                pass
            elif 0xC0 <= byte <= 0xCF:      # 地址命令：bits[3:1] 为段号
                self._seg = ((byte & 0x0E) >> 1) & 0x07
            elif 0x80 <= byte <= 0x8F:      # 显示控制
                self.display_on = bool(byte & 0x08)
                self.brightness = byte & 0x07
            else:
                self._expect_cmd = True     # 未知命令：下一字节仍当命令
        else:
            self._planes[self._seg] = byte & 0xFF
