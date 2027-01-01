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
                name = line.strip()[:-1]
                result[name] = address
            elif in_xseg and line.startswith("\t.ds "):
                address += int(line.split()[1], 16)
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
        self.assertEqual(m.display_text(), "b55     ")
        m.run_until_ms(1500)
        self.assertEqual(m.display_text(), " 0.000 00")
        self.assertTrue(m.powered)

    def test_digit_and_decimal_entry(self):
        for k, expect in [(12, " 1      "), (17, " 1.      "), (14, " 1.3     ")]:
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 150)
            self.assertEqual(self.m.display_text(), expect)

    def test_enter_pushes_value(self):
        for k in (12, 17, 14):
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 150)
        self.m.press(18, hold_ms=120, gap_ms=60)  # Enter
        self.m.run_until_ms(self.m.cpu.sim_ms + 200)
        self.assertEqual(self.m.display_text(), " 1.300 00")
        fstack0 = struct.unpack(
            "<f", self.m.cpu.xram[_xram_symbols()["_fstack"]:][:4])[0]
        self.assertAlmostEqual(fstack0, 1.3, places=6)

    def _stack(self):
        start = _xram_symbols()["_fstack"]
        return struct.unpack("<4f", self.m.cpu.xram[start:start + 16])

    def test_exponent_accepts_two_digits(self):
        for k in (12, 1, 13, 14, 18):  # 1 EE 23 ENTER
            self._press(k)
        self.assertAlmostEqual(self._stack()[0], 1e23, delta=1e16)
        for k in (12, 1, 12, 13, 14, 18):  # 1 EE 1234 ENTER，第三、四位忽略
            self._press(k)
        self.assertAlmostEqual(self._stack()[0], 1e12, delta=1e6)

    def test_input_overflow_preserves_stack(self):
        for k in (4, 18):  # 7 ENTER
            self._press(k)
        before = self._stack()
        for k in (12, 1, 5, 5, 18):  # 1 EE 99 ENTER
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._stack(), before)

    def test_input_overflow_stops_composed_word(self):
        for k in (4, 18, 4, 18):  # 7 ENTER 7 ENTER
            self._press(k)
        before = self._stack()
        # RNDI 的第一个 CFA 就是 p_commit；输入溢出后必须停止后续 CFA，
        # forth_press 的 RNDI 快照恢复也应保持原栈。
        # 1 EE 99，Fn Fn RNDI：两位指数也可能因单精度范围溢出
        for k in (12, 1, 5, 5, 0, 0, 13):
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        self.assertEqual(self._stack(), before)

    def test_memory_store_recall_clear(self):
        # 5（key_id 9）Fn Fn STO；CLX；MR；MC；MR。先清空 M 再验证完整流程
        for k in (0, 0, 10, 9, 0, 0, 8, 0, 0, 4, 0, 0, 9, 0, 0, 10, 0, 0, 9):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 0.000 00")
        memory = _xram_symbols()["_memory"]
        self.assertEqual(struct.unpack("<f", self.m.cpu.xram[memory:memory + 4])[0], 0.0)
        for k in (9, 0, 0, 8, 0, 0, 9):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 5.000 00")

    def test_memory_input_overflow_preserves_memory(self):
        memory = _xram_symbols()["_memory"]
        for k in (9, 0, 0, 8):  # 5 STO
            self._press(k)
        before = struct.unpack("<f", self.m.cpu.xram[memory:memory + 4])[0]
        for k in (9, 1, 5, 5, 0, 0, 8):  # 5 EE 99 STO
            self._press(k)
        self.assertEqual(self.m.display_text(), "E-0F    ")
        after = struct.unpack("<f", self.m.cpu.xram[memory:memory + 4])[0]
        self.assertEqual(after, before)

    def test_new_page2_key_layout(self):
        # S9–S12：STO/MR/MC/ABS；S13–S16：RND/RNDI/SEED/x!
        for k in (9, 2, 0, 0, 11):  # -5，ABS（key_id 11）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 5.000 00")
        for k in (9, 0, 0, 15):  # 5!（key_id 15）
            self._press(k)
        self.assertEqual(self.m.display_text(), " 120.0 00")

    def test_addition(self):
        for k in (12, 17, 14, 18, 13, 18, 19):  # 1.3 ENTER 2 ENTER +
            self.m.press(k, hold_ms=120, gap_ms=60)
            self.m.run_until_ms(self.m.cpu.sim_ms + 150)
        self.assertEqual(self.m.display_text(), " 3.300 00")

    def _press(self, k):
        self.m.press(k, hold_ms=120, gap_ms=60)
        self.m.run_until_ms(self.m.cpu.sim_ms + 150)

    def test_random_seed42_sequence(self):
        # 42 Fn Fn 3（SEED）→ Fn Fn 1（RND）×5：与主机测试/参考实现同序列
        for k in (8, 13, 0, 0, 14):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 0.000 00")  # SEED 消耗 X，X ← 旧 Y
        for expect in (" 28.02-03", " 423.9-03", " 225.9-03",
                       " 41.79-03", " 694.6-03"):
            self._press(0); self._press(0); self._press(12)
            self.assertEqual(self.m.display_text(), expect)

    def test_random_int_range(self):
        # SEED 42 后 1 ENTER 6 Fn Fn 2（RNDI 线程码）：首个结果 1，∈[1,6] 整数
        for k in (8, 13, 0, 0, 14):
            self._press(k)
        for k in (12, 18, 14, 0, 0, 13):
            self._press(k)
        self.assertEqual(self.m.display_text(), " 1.000 00")


class TestGuiLabels(unittest.TestCase):
    """GUI 三页标签与 src/forth.c 的 key_bytes 对应（防标签漂移）。"""

    def test_page2_memory_keys(self):
        from tools.simulator.gui import PAGE_LABELS
        self.assertEqual(len(PAGE_LABELS), 3)
        for page in PAGE_LABELS:
            self.assertEqual(len(page), 20)
        # Fn 页 2：S9–S12 STO/MR/MC/ABS，S13–S16 RND/RNDI/SEED/x!
        self.assertEqual(PAGE_LABELS[2][8:16],
                         ["STO", "MR", "MC", "ABS", "RND", "RNDI", "SEED", "x!"])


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
