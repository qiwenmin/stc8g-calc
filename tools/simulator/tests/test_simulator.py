"""模拟器回归测试（标准库 unittest，无第三方依赖）。

运行：
    python3 -m unittest discover -s tools/simulator/tests -v
"""

import os
import re
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", ".."))

from tools.simulator.cpu import CPU
from tools.simulator.hexloader import HexError, load_hex, parse_hex
from tools.simulator.machine import Machine
from tools.simulator.tm1638 import TM1638

def bcd_to_float(raw):
    """公开 BCD 格式 bcd_t（8 B：e, m[0..4], s, pad）→ float，值 = (-1)^s · D · 10^(e-99-8)，
    D 为 9 位（m[4] 低 nibble 恒 0）。按 9 位有效数字舍入，避免二进制浮点的末位噪声。"""
    digits = []
    for byte in raw[1:5]:
        digits += [byte >> 4, byte & 0x0F]
    digits.append(raw[5] >> 4)
    # 直接按十进制串转换，float() 做正确舍入（避免 10.0**n 的二进制误差）
    v = float("%de%d" % (int("".join(map(str, digits))), raw[0] - 99 - 8))
    return -v if raw[6] else v


HEX_PATH = os.path.join(
    os.path.dirname(__file__), "..", "..", "..",
    ".pio", "build", "STC8G1K17", "firmware.hex")
MAP_PATH = os.path.join(
    os.path.dirname(__file__), "..", "..", "..",
    ".pio", "build", "STC8G1K17", "firmware.map")
MEM_PATH = os.path.join(
    os.path.dirname(__file__), "..", "..", "..",
    ".pio", "build", "STC8G1K17", "firmware.mem")


def _map_symbols():
    """链接地址随代码尺寸漂移，从 map 读取，不写死本次构建地址。"""
    with open(MAP_PATH, encoding="utf-8") as fh:
        text = fh.read()
    symbols = {
        name: int(address, 16)
        for address, name in re.findall(
            r"^(?:C:)?\s+([0-9A-Fa-f]+)\s+([A-Za-z_][A-Za-z0-9_]*)(?:\s+\S+)?\s*$",
            text, re.MULTILINE)
    }
    stack_match = re.search(r"Stack starts at: 0x([0-9A-Fa-f]+)", text)
    if stack_match is None:
        with open(MEM_PATH, encoding="utf-8") as fh:
            mem_text = fh.read()
        stack_match = re.search(
            r"Stack starts at: 0x([0-9A-Fa-f]+)", mem_text)
    if stack_match is None:
        raise AssertionError("链接产物中缺少栈布局")
    return symbols, int(stack_match.group(1), 16) - 1


def _xram_symbols():
    """从构建产物还原静态 XRAM 变量地址，避免写死链接布局。"""
    with open(MAP_PATH, encoding="utf-8") as fh:
        map_text = fh.read()
    xseg = re.search(
        r"^XSEG\s+([0-9A-Fa-f]+)\s+([0-9A-Fa-f]+).*XDATA", map_text, re.MULTILINE)
    if xseg is None:
        raise AssertionError("链接产物中缺少 XSEG 布局")
    address = int(xseg.group(1), 16)

    modules = re.findall(r"^\s*(\S+\.rel)\s+\[\s*\]", map_text, re.MULTILINE)
    result = {}
    src_dir = os.path.join(os.path.dirname(__file__), "..", "..", "..")
    for rel in modules:
        rel_path = os.path.join(src_dir, rel)
        asm_path = rel_path[:-4] + ".asm"
        if not os.path.exists(rel_path) or not os.path.exists(asm_path):
            continue
        with open(rel_path, encoding="utf-8") as fh:
            rel_text = fh.read()
        area = re.search(r"^A XSEG size ([0-9A-Fa-f]+)", rel_text, re.MULTILINE)
        if area is None:
            continue
        with open(asm_path, encoding="utf-8") as fh:
            lines = fh.readlines()
        in_xseg = False
        for line in lines:
            if line.startswith("\t.area "):
                in_xseg = line.startswith("\t.area XSEG ")
            elif in_xseg and line.startswith("_") and line.rstrip().endswith(":"):
                name = line.strip().rstrip(":")      # 全局符号带 "::"，静态符号带 ":"
                result[name] = address
            elif in_xseg and line.startswith("\t.ds "):
                # SDCC 的 .ds 操作数：带 0x 前缀为十六进制，否则十进制
                operand = line.split()[1]
                address += int(operand, 16) if operand.lower().startswith("0x") else int(operand)
    return result


def _hex_record(addr, data, rtype=0):
    """构造一条校验和正确的 Intel HEX 记录。"""
    body = bytes([len(data), (addr >> 8) & 0xFF, addr & 0xFF, rtype]) + bytes(data)
    return ":" + body.hex().upper() + f"{(-sum(body)) & 0xFF:02X}"


class TestHexLoader(unittest.TestCase):
    def test_real_firmware_loads(self):
        code, _entry = load_hex(HEX_PATH)
        # 64 KiB 代码映像，未编程字节填充 0xFF
        self.assertEqual(len(code), 65536)
        # 复位向量指向 GSINIT；Timer2 向量指向链接后的 ISR。
        symbols, _stack_pointer = _map_symbols()
        self.assertEqual(list(code[:3]), [
            0x02, symbols["__sdcc_gsinit_startup"] >> 8,
            symbols["__sdcc_gsinit_startup"] & 0xFF])
        timer2 = symbols["_timer2_isr"]
        self.assertEqual(list(code[0x63:0x66]), [
            0x02, timer2 >> 8, timer2 & 0xFF])
        self.assertTrue(all(byte == 0xFF for byte in code[symbols["s_XINIT"]:]))

    def test_checksum_error(self):
        bad = _hex_record(0, [0x01, 0x02])[:-2] + "00"  # 故意破坏校验和
        with self.assertRaises(HexError):
            parse_hex(bad + "\n" + _hex_record(0, [], rtype=1) + "\n")

    def test_extended_address(self):
        text = "\n".join([
            _hex_record(0, [0x00, 0x00], rtype=4),   # 上位地址 0x0000
            _hex_record(0, [0x01, 0x02]),
            _hex_record(0, [0x00, 0x10], rtype=2),   # 段地址 0x0010 -> 基址 0x100
            _hex_record(0, [0x03, 0x04]),
            _hex_record(0, [], rtype=1),
        ]) + "\n"
        code, _ = parse_hex(text)
        self.assertEqual(code[0], 0x01)
        self.assertEqual(code[1], 0x02)
        self.assertEqual(code[0x100], 0x03)


class TestCpuSmoke(unittest.TestCase):
    def test_reset_runs_gsinit(self):
        code, _ = load_hex(HEX_PATH)
        cpu = CPU(code)
        cpu.reset()
        for _ in range(100):
            cpu.step()
        # GSINIT 已执行：SP 指向 SSEG 起始地址减一。
        _symbols, stack_pointer = _map_symbols()
        self.assertEqual(cpu.read_sfr(0x81), stack_pointer)
        self.assertGreater(cpu.pc, 0x6B)


class TestTm1638(unittest.TestCase):
    @staticmethod
    def _write_byte(tm, byte):
        for bit in range(8):
            tm.set_pin(0, 0, (byte >> bit) & 1)   # CLK 低，置 DIO
            tm.set_pin(0, 1, (byte >> bit) & 1)   # CLK 上升沿锁存

    def test_keyboard_read_command_not_swallowed(self):
        # 0x42 读键盘命令不得被当作数据命令吞掉（回归测试）：
        # 否则 _dio_in 不置位，键盘读全部返回 0。
        tm = TM1638()
        tm.set_pressed({4})  # 键 '7'：字节 2，bit 2
        tm.set_pin(0, 0, 0)  # STB 拉低
        self._write_byte(tm, 0x42)
        self.assertTrue(tm.dio_driven)
        # 读 4 字节：CLK 拉低后采样 DIO，拉高推进到下一位
        out = []
        for _ in range(4):
            val = 0
            for bit in range(8):
                tm.set_pin(0, 0, 0)  # CLK 下降沿：芯片送出当前位
                val |= tm.dio_level << bit
                tm.set_pin(0, 1, 0)  # CLK 上升沿：推进
            out.append(val)
        tm.set_pin(1, 1, 0)  # STB 拉高，帧结束
        self.assertEqual(out[2] & 0x04, 0x04)  # 字节 2 的 bit 2 被置位
        self.assertEqual(sum(bin(v).count("1") for v in out), 1)


class TestMachineEndToEnd(unittest.TestCase):
    def setUp(self):
        self.m = Machine(HEX_PATH)
        self.m.run_until_ms(1500)

    def test_boot_banner_then_zero(self):
        m = Machine(HEX_PATH)
        m.run_until_ms(300)
        self.assertEqual(m.display_text(), "b61     ")
        m.run_until_ms(1500)
        self.assertEqual(m.display_text(), " 0.000 00")
        self.assertTrue(m.powered)

    def test_digit_and_decimal_entry(self):
        for k, expect in [(12, " 1      "), (17, " 1.      "), (14, " 1.3     ")]:
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 600)
            self.assertEqual(self.m.display_text(), expect)

    def test_input_echo_scrolls_after_seven_chars(self):
        # 位置 0 是符号，输入串占 1..7；第 8 个字符起右对齐滚动。旧固件阈值写成 > 8，
        # 恰好 8 个字符时第 8 个被写到位置 8（不可见），第 9 个才一下子滚两位
        for k, expect in [(12, " 1"), (13, " 12"), (14, " 123"), (8, " 1234"), (9, " 12345"),
                          (10, " 123456"), (4, " 1234567"), (5, " 2345678"), (6, " 3456789")]:
            self._press(k)
            self.assertEqual(self.m.display_text().rstrip(), expect)
        self._press(1)                                   # EE
        self.assertEqual(self.m.display_text().rstrip(), " 456789E")
        self._press(6); self._press(12)                   # 91（99 会溢出）
        self.assertEqual(self.m.display_text().rstrip(), " 6789E91")
        self._press(18)
        self.assertEqual(self._stack()[0], 123456789e91)

    def test_enter_pushes_value(self):
        for k in (12, 17, 14):
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 150)
        self.m.press(18, hold_ms=120, gap_ms=60)  # Enter
        self.m.run_until_ms(self.m.cpu.sim_ms + 200)
        self.assertEqual(self.m.display_text(), " 1.300 00")
        fstack0 = bcd_to_float(self.m.cpu.xram[_xram_symbols()["_fstack"]:][:8])
        self.assertEqual(fstack0, 1.3)          # BCD 精确

    def _stack(self):
        start = _xram_symbols()["_fstack"]
        return tuple(bcd_to_float(self.m.cpu.xram[start + 8 * i:start + 8 * i + 8]) for i in range(4))

    def _memory(self):
        addr = _xram_symbols()["_memory"]
        return bcd_to_float(self.m.cpu.xram[addr:addr + 8])

    def test_exponent_accepts_two_digits(self):
        for k in (12, 1, 13, 14, 18):  # 1 EE 23 ENTER
            self._press(k)
        self.assertEqual(self._stack()[0], 1e23)
        for k in (12, 1, 12, 13, 14, 18):  # 1 EE 1234 ENTER，第三、四位忽略
            self._press(k)
        self.assertEqual(self._stack()[0], 1e12)

    def test_input_big_exponent_ok(self):
        # 1 EE 99 在 BCD 下合法（旧 float 版溢出）
        for k in (12, 1, 6, 6, 18):  # 1 EE 99 ENTER（'9' 是 key_id 6）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 1.000 99")
        self.assertEqual(self._stack()[0], 1e99)

    def test_input_overflow_preserves_stack(self):
        for k in (4, 18):  # 7 ENTER
            self._press(k)
        before = self._stack()
        # 999999999 EE 99 → 9.99…×10^107 → E-0F，栈不变（'9' 是 key_id 6）
        for k in (6, 6, 6, 6, 6, 6, 6, 6, 6, 1, 6, 6, 18):
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._stack(), before)

    def test_input_overflow_stops_composed_word(self):
        for k in (4, 18, 4, 18):  # 7 ENTER 7 ENTER
            self._press(k)
        before = self._stack()
        # RNDI 的第一个 CFA 就是 p_commit；输入溢出后必须停止后续 CFA，
        # forth_press 的 RNDI 快照恢复也应保持原栈。
        # 999999999 EE 99，Fn Fn RNDI：输入溢出后必须停止后续 CFA
        for k in (6, 6, 6, 6, 6, 6, 6, 6, 6, 1, 6, 6, 0, 0, 10):
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._stack(), before)

    def test_memory_store_recall(self):
        # STO/RCL 为 HP 语义（S2/S3）：RCL 先提交输入再把 M 压入 X；没有 MC，清 M 用 0 STO
        for k in (9, 0, 0, 1):          # 5 Fn Fn STO
            self._press(k)
        self.assertEqual(self._memory(), 5.0)
        self.assertEqual(self._stack()[:2], (5.0, 0.0))   # STO 不动栈
        for k in (4, 18):               # 7 ENTER
            self._press(k)
        self.assertEqual(self._stack()[:2], (7.0, 5.0))
        for k in (0, 0, 2):             # Fn Fn RCL → M 压入 X，7 上移到 Y
            self._press(k)
        self.assertEqual(self.m.display_text(), " 5.000 00")
        self.assertEqual(self._stack()[:3], (5.0, 7.0, 5.0))
        for k in (0, 0, 2):             # 再 RCL
            self._press(k)
        self._press(11)                  # ×（主页面）：5 × 5 = 25
        self.assertEqual(self.m.display_text(), " 25.00 00")
        for k in (16, 0, 0, 1):         # 0 Fn Fn STO：M 清零，栈里压入一个 0
            self._press(k)
        self.assertEqual(self._memory(), 0.0)
        self.assertEqual(self._stack()[0], 0.0)
        for k in (0, 0, 6, 0, 0, 2):    # DROP 找回 25，再 RCL 读到清零后的 M
            self._press(k)
        self.assertEqual(self.m.display_text(), " 0.000 00")
        self.assertEqual(self._stack()[:2], (0.0, 25.0))

    def test_memory_input_overflow_preserves_memory(self):
        for k in (9, 0, 0, 1):  # 5 STO
            self._press(k)
        before = self._memory()
        # 999999999 EE 99 STO：输入溢出，M 不变、栈不变
        before_stack = self._stack()
        for k in (6, 6, 6, 6, 6, 6, 6, 6, 6, 1, 6, 6, 0, 0, 1):
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._memory(), before)
        self.assertEqual(self._stack(), before_stack)
        # 999999999 EE 99 Fn Fn RCL：COMMIT 出错，不压 M
        for k in (6, 6, 6, 6, 6, 6, 6, 6, 6, 1, 6, 6, 0, 0, 2):
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._memory(), before)
        self.assertEqual(self._stack(), before_stack)

    def test_nine_digit_input_and_arithmetic(self):
        # 123456789 ENTER 1 + → 123456790（9 位精确）
        for k in (12, 13, 14, 8, 9, 10, 4, 5, 6, 18):
            self._press(k)
        for k in (12, 19):  # 1 +
            self._press(k)
        self.assertEqual(self.m.display_text(), " 123.5 06")
        self.assertEqual(self._stack()[0], 123456790.0)
        # 第 10 位有效数字起被忽略：123456789.1111 → 123456789
        for k in (12, 13, 14, 8, 9, 10, 4, 5, 6, 17, 12, 12, 12, 12, 18):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 123.5 06")

    def test_fn_long_press_preview_seven_digits(self):
        for k in (12, 17, 8, 18):  # 1.4 ENTER
            self._press(k)
        self.m.key_down(0)       # Fn 长按 → 7 位预览
        self.m.run_until_ms(self.m.cpu.sim_ms + 1000)
        self.assertEqual(self.m.display_text(), " 1.400000")
        self.m.key_up(0)
        self.m.run_until_ms(self.m.cpu.sim_ms + 100)
        self.assertEqual(self.m.display_text(), " 1.400 00")

    def test_new_page2_key_layout(self):
        # 第 4 行 S13–S16：INT/FRAC/ABS/x!；S12 与第 5 行预留
        for k in (9, 2, 0, 0, 14):  # -5，ABS（key_id 14 = S15）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 5.000 00")
        for k in (9, 0, 0, 15):  # 5!（key_id 15 = S16）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 120.0 00")
        for k in (14, 17, 4, 9, 0, 0, 12):  # 3.75 Fn Fn INT（S13）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 3.000 00")
        for k in (14, 17, 4, 9, 0, 0, 13):  # 3.75 Fn Fn FRAC（S14）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 750.0-03")
        before = self._stack()
        for key in (11, 16, 17, 18, 19):  # S12/S17–S20 预留
            self._press(0); self._press(0)
            self._press(key)
            # 预留键会阻塞鸣叫；等待主循环执行完并自动回到 Page 0。
            self.m.run_until_ms(self.m.cpu.sim_ms + 3000)
            self.assertEqual(self._stack(), before)
            self.assertEqual(self.m.display_text(), " 750.0-03")

    def test_page2_stack_key_layout(self):
        # 第 1 行 S2/S3/S4：STO/RCL/X↔Y（STO/RCL 见 test_memory_store_recall）；
        # 第 2 行 S5–S8：CLX/CLST/DROP/ROLL
        for k in (12, 18, 13):  # 1 ENTER 2
            self._press(k)
        self._press(0); self._press(0)
        self.m.press(3, hold_ms=120)  # S4 短按 X↔Y：120 ms < 800 ms
        self.m.run_until_ms(self.m.cpu.sim_ms + 150)
        self.assertEqual(self.m.display_text(), " 1.000 00")
        self.assertEqual(self._stack()[:2], (1.0, 2.0))
        for k in (12, 18, 13):  # 1 ENTER 2（X↔Y 之后栈顶是 2）
            self._press(k)
        for k in (0, 0, 3):  # X↔Y（与 S4 同一键的常规注入路径）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 1.000 00")
        for k in (0, 0, 6):  # DROP：X ← 上面的 2
            self._press(k)
        self.assertEqual(self.m.display_text(), " 2.000 00")
        for k in (12, 18, 13, 18, 14, 18, 8, 18):  # 1 ENTER 2 ENTER 3 ENTER 4 ENTER
            self._press(k)
        for k in (0, 0, 7):  # ROLL
            self._press(k)
        self.assertEqual(self.m.display_text(), " 3.000 00")

    def _page(self):
        """固件 main.c 的 page 变量（经 .map 定位的 IRAM 全局符号 _page）。"""
        addr = self.m.iram_symbol("_page")
        self.assertIsNotNone(addr, "链接产物中缺少 _page（main.c 的 page 须为全局变量）")
        return self.m.cpu.iram[addr]

    def test_fn_page_is_one_shot_for_every_key(self):
        # Fn 页是一次性的：任何键执行完都回 Page 0，S4（页 1 的 C、页 2 的
        # X↔Y）也不例外。GUI 曾把键 3 排除在“回 Page 0”之外，Fn 页按
        # C/FRAC 后键帽停留在 Fn 页而固件已回 Page 0（再按 sin 实际输入 7）。
        self.assertEqual(self._page(), 0)
        self._press(0)                                   # Fn → 页 1，横幅 F1
        self.assertEqual(self.m.display_text(), "F1      ")
        self.assertEqual(self._page(), 1)
        self.m.key_down(0); self.m.run_until_ms(self.m.cpu.sim_ms + 1000)   # 长按：预览不切页
        self.m.key_up(0); self.m.run_until_ms(self.m.cpu.sim_ms + 300)
        self.assertEqual(self._page(), 1)
        self.m.press(3, hold_ms=120)                     # S4 短按 = C
        self.m.run_until_ms(self.m.cpu.sim_ms + 300)
        self.assertEqual(self._page(), 0)
        self.assertEqual(self.m.display_text(), " 0.000 00")
        self._press(0); self._press(0)                   # Fn Fn → 页 2，横幅 F2
        self.assertEqual(self.m.display_text(), "F2      ")
        self.assertEqual(self._page(), 2)
        self.m.press(3, hold_ms=120)                     # S4 短按 = X↔Y
        self.m.run_until_ms(self.m.cpu.sim_ms + 300)
        self.assertEqual(self._page(), 0)
        self._press(0); self._press(0); self._press(7)   # ROLL
        self.assertEqual(self._page(), 0)
        self._press(0); self._press(5)                   # 页 1 的 cos
        self.assertEqual(self._page(), 0)

    def test_s4_long_press_still_powers_off(self):
        # Fn Fn 后长按 S4 必须关机，不能误执行 X↔Y
        self._press(0); self._press(0)
        self.m.key_down(3)
        self.m.run_until_ms(self.m.cpu.sim_ms + 1000)
        self.m.key_up(3)
        self.m.run_until_ms(self.m.cpu.sim_ms + 600)
        self.assertFalse(self.m.powered)

    def test_addition(self):
        for k in (12, 17, 14, 18, 13, 18, 19):  # 1.3 ENTER 2 ENTER +
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 600)
        self.assertEqual(self.m.display_text(), " 3.300 00")

    def _press(self, k):
        # BCD 运算（一次乘法 ≈ 数万条指令，RNDI 十余次运算）比 float 库慢得多，
        # 等足够长的模拟时间再读显示
        self.m.press(k, hold_ms=120, gap_ms=60)
        self.m.run_until_ms(self.m.cpu.sim_ms + 600)

    def test_random_seed42_sequence(self):
        # 42 Fn Fn SEED（S9 = key 8）→ Fn Fn RND（S10 = key 9）×5：与主机测试/参考实现同序列
        for k in (8, 13, 0, 0, 8):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 0.000 00")  # SEED 消耗 X，X ← 旧 Y
        # 新生成器（设计 06 §7.9）：序列由 tools/host-tests/rnd_model.py 给出（9 位）
        for expect in (" 373.7-03", " 990.2-03", " 436.8-03",
                       " 677.0-03", " 544.3-03"):
            self._press(0); self._press(0); self._press(9)
            self.assertEqual(self.m.display_text(), expect)

    def test_boot_sequence_depends_on_first_key_time(self):
        # 上电路径周期确定，forth_init 里用 io_millis 做的种子每次开机都相同（模拟器实测
        # 104 ms），没有混入时每次开机的 RND 序列一模一样。FW_VER 61 起开机后第一次按键的
        # 时刻由 main.c 混入状态（math_random_mix）：第一次按键时刻不同 → 序列不同；
        # 同一时刻 → 相同（确定性）。SEED 在混合之后仍给出文档序列（见上一个测试）。
        def boot_first_rnd(first_key_ms):
            self.m.reset()
            self.m.run_until_ms(first_key_ms)
            for k in (0, 0, 9):               # Fn（开机后第一个键）Fn RND
                self._press(k)
            return self._stack()[0]
        a = boot_first_rnd(1500)
        self.assertEqual(a, boot_first_rnd(1500))
        b = boot_first_rnd(1900)
        self.assertNotEqual(a, b)
        self.assertTrue(0.0 <= a < 1.0 and 0.0 <= b < 1.0)

    def test_random_int_range(self):
        # SEED 42 后 1 ENTER 3（key 14 = '3'）Fn Fn RNDI（S11 = key 10，线程码）：
        # 闭区间 [1,3]：u = 0.3737 → INT(1 + 3·u) = INT(2.121) = 2
        for k in (8, 13, 0, 0, 8):
            self._press(k)
        for k in (12, 18, 14, 0, 0, 10):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 2.000 00")


class TestGuiLabels(unittest.TestCase):
    """GUI 三页标签与 src/forth.c 的 key_bytes 对应（防标签漂移）。"""

    def test_page2_memory_keys(self):
        from tools.simulator.gui import PAGE_LABELS
        self.assertEqual(len(PAGE_LABELS), 3)
        for page in PAGE_LABELS:
            self.assertEqual(len(page), 20)
        # Fn 页 2 的布局（设计 02 §3.3）：S4 短按 X↔Y、长按由主循环关机
        # Fn 页 1 的幂/根：键帽标 yˣ、ˣ√y（字母 = 栈寄存器，与 RPN 顺序一致）
        self.assertEqual(PAGE_LABELS[1][15], "yˣ")
        self.assertEqual(PAGE_LABELS[1][19], "ˣ√y")
        self.assertEqual(PAGE_LABELS[2],
                         ["Fn", "STO", "RCL", "X↔Y",
                          "CLX", "CLST", "DROP", "ROLL",
                          "SEED", "RND", "RNDI", "·",
                          "INT", "FRAC", "ABS", "x!",
                          "·", "·", "·", "·"])


class TestMachineResetThrottling(unittest.TestCase):
    """复位后 _run_loop 节流锚点须重新对齐墙钟：sim_ms 不得跑在墙钟前面
    （旧代码复位不止线程，锚点过期致线程空转抢占 CPU、GUI 卡顿）。"""

    def test_sim_ms_tracks_wall_after_reset(self):
        import time
        m = Machine(HEX_PATH)
        m.start()
        time.sleep(3.0)   # 先跑久些：旧锚点偏差随前期时长线性放大
        m.reset()
        m.start()
        time.sleep(1.0)
        sim = m.cpu.sim_ms
        m.stop()
        self.assertGreater(sim, 300)   # 推进中
        self.assertLess(sim, 1350)     # 未显著跑在墙钟（1.0 s）前面（旧代码 ~1570）


if __name__ == "__main__":
    unittest.main()
