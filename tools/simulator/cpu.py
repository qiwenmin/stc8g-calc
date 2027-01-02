"""MCS-51（8051）CPU 模拟器。

面向 SDCC 4.4 为本固件生成的代码：标准指令集（无 STC 扩展指令）、
小存储器模型、P3 口 + AUXR/IE2 上的 Timer2 中断。周期数按经典
12T MCS-51 近似（跳转/调用/MOVX/MOVC 2、MUL/DIV 4、其余多为 1），
仅用于 Timer2 时基（固件按 921 个机器周期 = 1 ms 装载 T2H:T2L）。

Timer2 向量：SDCC `__interrupt(12)` 把处理程序的 LJMP 放在 0x63，
STC8G1K17 的 Timer2 中断向量即 0x63（启用位 IE2.2，运行位 AUXR.4，
重载值 T2H:T2L）。固件从不读 TF2，故标志位只在模拟器内部维护。

编码对照以 SDCC 生成的 .lst（助记符 + 字节）核实；固件实际未用
ACALL/AJMP，按通行编码（目标 = ((op & 7) << 8) | 低字节）实现。
"""

from __future__ import annotations

SP, DPL, DPH = 0x81, 0x82, 0x83
PSW, ACC, BREG = 0xD0, 0xE0, 0xF0
AUXR, IE, IE2 = 0x8E, 0xA8, 0xAF
T2H, T2L = 0xD6, 0xD7
TIMER2_VECTOR = 0x63

CY, AC, F0, RS1, RS0, OV, PBIT = 7, 6, 5, 4, 3, 2, 0

# 周期表（近似）：默认 1；2 周期组与 4 周期 MUL/DIV 见下。
CYCLES = [1] * 256
for _op in list(range(0x10, 0x18)) + list(range(0x20, 0x28)) + list(range(0x30, 0x38)) \
        + list(range(0x80, 0x90)) + list(range(0x90, 0x98)) + list(range(0xA0, 0xA8)) \
        + list(range(0xB0, 0xC0)) + list(range(0xC0, 0xC8)) + list(range(0xD0, 0xE0)) \
        + list(range(0xE0, 0xE8)) + list(range(0xF0, 0xF8)):
    CYCLES[_op] = 2
for _op in (0x02, 0x12, 0x22, 0x32, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90, 0xA0,
            0xC0, 0xD0, 0xE0, 0xF0, 0x93, 0xA3, 0xA4, 0xA5, 0xD4, 0xE4, 0xF4,
            0x74, 0x75, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C,
            0x8D, 0x8E, 0x8F, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
            0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
            0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
            0xC2, 0xC3, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD2,
            0xD3, 0xE5, 0xF5, 0xE6, 0xF6, 0xE7, 0xF7, 0xE8, 0xF8, 0x24, 0x25,
            0x26, 0x27, 0x34, 0x35, 0x36, 0x37, 0x44, 0x45, 0x46, 0x47, 0x54,
            0x55, 0x56, 0x57, 0x64, 0x65, 0x66, 0x67, 0x94, 0x95, 0x96, 0x97,
            0x28, 0x29, 0x2A, 0x2B, 0x38, 0x39, 0x3A, 0x3B, 0x48, 0x49, 0x4A,
            0x4B, 0x58, 0x59, 0x5A, 0x5B, 0x68, 0x69, 0x6A, 0x6B, 0x98, 0x99,
            0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F, 0x78, 0x79, 0x7A, 0x7B, 0x7C,
            0x7D, 0x7E, 0x7F, 0x76, 0x77):
    CYCLES[_op] = 2
# 单周期 ALU（Rn/@Ri/direct）与位操作修正
for _op in (0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
            0x14, 0x15, 0x16, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
            0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x34, 0x35, 0x36,
            0x37, 0x38, 0x39, 0x3A, 0x3B, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
            0x4A, 0x4B, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B, 0x64,
            0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x94, 0x95, 0x96, 0x97,
            0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F, 0x03, 0x13, 0x33,
            0xE4, 0xD4):
    CYCLES[_op] = 1
CYCLES[0xA4] = 4  # MUL AB
CYCLES[0x84] = 4  # DIV AB
CYCLES[0xF4] = 1  # CPL A
CYCLES[0x93] = 2  # MOVC A,@A+DPTR
CYCLES[0xA3] = 1  # INC DPTR
CYCLES[0xD4] = 1  # DA


class CPU:
    def __init__(self, code: bytearray, peripherals=None):
        self.code = code
        self.peripherals = peripherals
        self._build_dispatch()
        self.reset()

    # ------------------------------------------------------------------
    def reset(self) -> None:
        self.iram = bytearray(256)          # 0x00-0x7F（含 4 个寄存器组）
        self.xram = bytearray(65536)        # @DPTR 可达 64 KiB，固件只用前 1 KiB
        self.sfr = [0] * 256                # 0x80-0xFF
        self.pc = 0
        self.a = 0
        self.b = 0
        self.dptr = 0
        self.sp = 0x07
        self.psw = 0
        self.ea = 0
        self.cycles = 0
        self.instr_count = 0
        self.timer2_counter = 0
        self.tf2 = False
        self.in_interrupt = False
        self.sim_ms = 0
        self.stop_requested = False

    # ------------------------------------------------------------------
    # SFR / 直接寻址 / 位寻址
    # ------------------------------------------------------------------
    def read_sfr(self, addr: int) -> int:
        if addr == ACC:
            return self.a
        if addr == BREG:
            return self.b
        if addr == SP:
            return self.sp
        if addr == DPL:
            return self.dptr & 0xFF
        if addr == DPH:
            return (self.dptr >> 8) & 0xFF
        if addr == PSW:
            return self.psw
        if addr in (IE, IE2):
            return (self.sfr[addr] & 0x7F) | (self.ea << 7)
        if self.peripherals is not None:
            v = self.peripherals.read_sfr(addr)
            if v is not None:
                return v & 0xFF
        return self.sfr[addr]

    def write_sfr(self, addr: int, val: int) -> None:
        val &= 0xFF
        if addr == ACC:
            self.a = val
        elif addr == BREG:
            self.b = val
        elif addr == SP:
            self.sp = val
        elif addr == DPL:
            self.dptr = (self.dptr & 0xFF00) | val
        elif addr == DPH:
            self.dptr = (self.dptr & 0x00FF) | (val << 8)
        elif addr == PSW:
            self.psw = val
            self._set_parity()
        elif addr in (IE, IE2):
            self.ea = (val >> 7) & 1
            self.sfr[addr] = val & 0x7F
        elif self.peripherals is not None and self.peripherals.write_sfr(addr, val):
            pass
        else:
            self.sfr[addr] = val

    def read_direct(self, addr: int) -> int:
        # 直接寻址是物理地址（0x00-0x7F 为 IRAM，0x80+ 为 SFR）；
        # 银行相对只发生在 Rn 寻址（见 _rn()）。
        if addr < 0x80:
            return self.iram[addr]
        return self.read_sfr(addr)

    def write_direct(self, addr: int, val: int) -> None:
        val &= 0xFF
        if addr < 0x80:
            self.iram[addr] = val
        else:
            self.write_sfr(addr, val)

    # @Ri 间接寻址只访问 IRAM（0x00-0xFF），不访问 SFR（0x80+）。
    def read_ram(self, addr: int) -> int:
        return self.iram[addr & 0xFF]

    def write_ram(self, addr: int, val: int) -> None:
        self.iram[addr & 0xFF] = val & 0xFF

    def read_bit(self, bitaddr: int) -> int:
        # 0x00-0x7F：位寻址 RAM（字节 = 0x20 + bitaddr>>3）；
        # 0x80-0xFF：SFR 位，SDCC 编码为 字节地址 + 位号
        # （如 P3_3 = 0xB3 → 字节 0xB0、位 3），故字节 = bitaddr & 0xF8。
        if bitaddr < 0x80:
            return (self.iram[0x20 + (bitaddr >> 3)] >> (bitaddr & 7)) & 1
        return (self.read_sfr(bitaddr & 0xF8) >> (bitaddr & 7)) & 1

    def write_bit(self, bitaddr: int, val: int) -> None:
        val &= 1
        if bitaddr < 0x80:
            addr = 0x20 + (bitaddr >> 3)
            if val:
                self.iram[addr] |= 1 << (bitaddr & 7)
            else:
                self.iram[addr] &= ~(1 << (bitaddr & 7))
        else:
            byte_addr = bitaddr & 0xF8
            cur = self.read_sfr(byte_addr)
            self.write_sfr(byte_addr, (cur & ~(1 << (bitaddr & 7))) | (val << (bitaddr & 7)))

    # ------------------------------------------------------------------
    # 标志位 / 算术
    # ------------------------------------------------------------------
    def _set_parity(self) -> None:
        self.psw = (self.psw & 0xFE) | (bin(self.a).count("1") & 1)

    def _set_flag(self, bit: int, on: bool) -> None:
        if on:
            self.psw |= 1 << bit
        else:
            self.psw &= ~(1 << bit)

    def _add(self, val: int, carry: bool) -> None:
        r = self.a + val + (1 if carry else 0)
        self._set_flag(AC, ((self.a & 0x0F) + (val & 0x0F) + (1 if carry else 0)) > 0x0F)
        self._set_flag(OV, (self.a ^ r) & (val ^ r) & 0x80 != 0)
        self._set_flag(CY, r > 0xFF)
        self.a = r & 0xFF
        self._set_parity()

    def _sub(self, val: int, borrow: bool) -> None:
        r = self.a - val - (1 if borrow else 0)
        self._set_flag(AC, (self.a & 0x0F) - (val & 0x0F) - (1 if borrow else 0) < 0)
        self._set_flag(OV, (self.a ^ val) & (self.a ^ r) & 0x80 != 0)
        self._set_flag(CY, r < 0)
        self.a = r & 0xFF
        self._set_parity()

    def _alu(self, kind: int, val: int) -> None:
        """kind: 0 ADD, 1 ADDC, 2 SUBB, 3 ORL, 4 ANL, 5 XRL（均作用于 A）。"""
        if kind == 0:
            self._add(val, False)
        elif kind == 1:
            self._add(val, bool(self.psw & (1 << CY)))
        elif kind == 2:
            self._sub(val, bool(self.psw & (1 << CY)))
        elif kind == 3:
            self.a = (self.a | val) & 0xFF
            self._set_parity()
        elif kind == 4:
            self.a = self.a & val
            self._set_parity()
        else:
            self.a = self.a ^ val
            self._set_parity()

    # ------------------------------------------------------------------
    # 取指 / 栈
    # ------------------------------------------------------------------
    def _f8(self) -> int:
        v = self.code[self.pc]
        self.pc = (self.pc + 1) & 0xFFFF
        return v

    def _f16(self) -> int:
        return (self._f8() << 8) | self._f8()

    def _rel(self) -> None:
        off = self._f8()
        if off >= 0x80:
            off -= 0x100
        self.pc = (self.pc + off) & 0xFFFF

    def _rel_if(self, cond: bool) -> None:
        off = self._f8()
        if cond:
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    def _rn(self, op: int) -> int:
        # 银行由 PSW.RS1(bit 4) 与 PSW.RS0(bit 3) 决定（bit 5 是 F0，非银行位）。
        return ((((self.psw >> 4) & 1) << 4) + (((self.psw >> 3) & 1) << 3)) + (op & 7)

    def _ri(self, idx: int) -> int:
        # R0/R1 的值（银行相对）：@Ri 的间接地址。
        return self.iram[((((self.psw >> 4) & 1) << 4) + (((self.psw >> 3) & 1) << 3)) | idx]

    def _push(self, val: int) -> None:
        self.sp = (self.sp + 1) & 0xFF
        self.write_ram(self.sp, val)

    def _pop(self) -> int:
        v = self.read_ram(self.sp)
        self.sp = (self.sp - 1) & 0xFF
        return v

    def _call(self, addr: int) -> None:
        self._push(self.pc & 0xFF)
        self._push((self.pc >> 8) & 0xFF)
        self.pc = addr

    def _ret(self) -> None:
        # 栈顶是后压入的高字节，先弹高字节再弹低字节。
        hi = self._pop()
        lo = self._pop()
        self.pc = (hi << 8) | lo

    # ------------------------------------------------------------------
    # Timer2 / 中断
    # ------------------------------------------------------------------
    def _tick(self, cycles: int) -> None:
        self.cycles += cycles
        if (self.sfr[AUXR] >> 4) & 1:  # TR2
            cnt = self.timer2_counter + cycles
            if cnt >= 0x10000:
                self.timer2_counter = (self.sfr[T2H] << 8) | self.sfr[T2L]
                self.tf2 = True
                self.sim_ms += 1
            else:
                self.timer2_counter = cnt

    def _check_interrupt(self) -> None:
        if self.tf2 and not self.in_interrupt and self.ea and ((self.sfr[IE2] >> 2) & 1):
            self.tf2 = False
            self.in_interrupt = True
            self._call(TIMER2_VECTOR)

    # ------------------------------------------------------------------
    def run_batch(self, n: int) -> None:
        for _ in range(n):
            if self.stop_requested:
                return
            self.step()

    def step(self) -> None:
        # 内联取指，避免每个指令一次方法调用
        op = self.code[self.pc]
        self.pc = (self.pc + 1) & 0xFFFF
        self.instr_count += 1

        # ---- 单字节控制 / 旋转 / 交换 ----
    def _h0(self, op):
        self.write_direct(self._f8(), self._f8())

    def _h1(self, op):
        self.a = self.read_direct(self._f8())
        self._set_parity()

    def _h2(self, op):
        self.write_direct(self._f8(), self.a)

    def _h3(self, op):
        self.a = self._f8()
        self._set_parity()

    def _h4(self, op):
        self.a = self.xram[self.dptr]
        self._set_parity()

    def _h5(self, op):
        self.xram[self.dptr] = self.a

    def _h6(self, op):
        self.write_bit(self._f8(), 0)

    def _h7(self, op):
        self.write_bit(self._f8(), 1)

    def _h8(self, op):
        self.a = (self.a + 1) & 0xFF
        self._set_parity()

    def _h9(self, op):
        addr = self._f8()
        self.write_direct(addr, (self.read_direct(addr) + 1) & 0xFF)

    def _h10(self, op):
        self._rel_if(self.a == 0)

    def _h11(self, op):
        self._rel_if(self.a != 0)

    def _h12(self, op):
        self._push(self.read_direct(self._f8()))

    def _h13(self, op):
        self.write_direct(self._f8(), self._pop())

    def _h14(self, op):
        self._call(self._f16())

    def _h15(self, op):
        self.pc = self._f16()

    def _h16(self, op):
        self._rel()

    def _h17(self, op):
        self._ret()

    def _h18(self, op):
        self._ret()
        self.in_interrupt = False

    def _h19(self, op):
        pass

    def _h20(self, op):
        self.a = 0
        self._set_parity()

    # ---- 条件跳转 / 位跳转 ----

    def _h21(self, op):
        self.dptr = (self.dptr + 1) & 0xFFFF

    def _h22(self, op):
        self.a ^= 0xFF
        self._set_parity()

    def _h23(self, op):
        self.a = ((self.a & 0x0F) << 4) | ((self.a >> 4) & 0x0F)
        self._set_parity()

    def _h24(self, op):
        self.write_ram(self._ri(0), self.read_direct(self._f8()))

    def _h25(self, op):
        self.a = (self.a >> 1) | ((self.a & 1) << 7)
        self._set_parity()

    def _h26(self, op):
        carry_out = self.a & 1
        self.a = (self.a >> 1) | (((self.psw >> CY) & 1) << 7)
        self._set_flag(CY, bool(carry_out))
        self._set_parity()

    def _h27(self, op):
        carry_out = (self.a >> 7) & 1
        self.a = ((self.a << 1) & 0xFF) | (1 if (self.psw & (1 << CY)) else 0)
        self._set_flag(CY, bool(carry_out))
        self._set_parity()

    def _h_rl(self, op):
        # RL A：不带进位循环左移，不影响 CY（此前误实现为 RLC A）
        self.a = ((self.a << 1) | (self.a >> 7)) & 0xFF
        self._set_parity()

    def _h28(self, op):
        r = self.a * self.b
        self.a = r & 0xFF
        self.b = (r >> 8) & 0xFF
        self._set_flag(CY, False)
        self._set_flag(OV, self.a > 0x80 or self.b > 0x80)
        self._set_parity()

    def _h29(self, op):
        if self.b == 0:
            self.a = 0xFF
            self._set_flag(CY, True)
            self._set_flag(OV, True)
        else:
            self.a, self.b = divmod(self.a, self.b)
            self._set_flag(CY, False)
            self._set_flag(OV, False)
        self._set_parity()

    def _h30(self, op):
        if (self.psw & (1 << AC)) or (self.a & 0x0F) > 9:
            self.a = (self.a + 0x06) & 0xFF
        if (self.psw & (1 << CY)) or self.a > 0x99:
            self.a = (self.a + 0x60) & 0xFF
            self._set_flag(CY, True)
        self._set_parity()

    def _h31(self, op):
        self._rel_if(bool(self.psw & (1 << CY)))

    def _h32(self, op):
        self._rel_if(not (self.psw & (1 << CY)))

    def _h33(self, op):
        bit = self._f8()
        off = self._f8()
        if self.read_bit(bit):
            self.write_bit(bit, 0)
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    def _h34(self, op):
        bit = self._f8()
        off = self._f8()
        if self.read_bit(bit):
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    def _h35(self, op):
        bit = self._f8()
        off = self._f8()
        if not self.read_bit(bit):
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    # ---- INC / DEC ----

    def _h36(self, op):
        self.write_ram(self._ri(0), (self.read_ram(self._ri(0)) + 1) & 0xFF)

    def _h37(self, op):
        self.write_ram(self._ri(1), (self.read_ram(self._ri(1)) + 1) & 0xFF)

    def _h38(self, op):
        self.a = (self.a - 1) & 0xFF
        self._set_parity()

    def _h39(self, op):
        addr = self._f8()
        self.write_direct(addr, (self.read_direct(addr) - 1) & 0xFF)

    def _h40(self, op):
        self.write_ram(self._ri(0), (self.read_ram(self._ri(0)) - 1) & 0xFF)

    def _h41(self, op):
        self.write_ram(self._ri(1), (self.read_ram(self._ri(1)) - 1) & 0xFF)

    def _h42(self, op):
        self.a = self.code[(self.dptr + self.a) & 0xFFFF]
        self._set_parity()

    def _h43(self, op):
        self.a = self.code[(self.pc + self.a) & 0xFFFF]
        self._set_parity()

    # ---- PUSH / POP / XCH ----

    def _h44(self, op):
        addr = ((self.read_sfr(0x80) << 8) | self._ri(op & 1))
        self.a = self.xram[addr & 0xFFFF]
        self._set_parity()

    def _h45(self, op):
        addr = ((self.read_sfr(0x80) << 8) | self._ri(op & 1))
        self.xram[addr & 0xFFFF] = self.a

    def _h46(self, op):
        addr = self._f8()
        self.a, v = self.read_direct(addr), self.a
        self.write_direct(addr, v)
        self._set_parity()

    def _h47(self, op):
        self.write_bit(self._f8(), (self.psw >> CY) & 1)

    def _h48(self, op):
        self._set_flag(CY, self.read_bit(self._f8()))

    def _h49(self, op):
        bit = self._f8()
        self.write_bit(bit, 1 - self.read_bit(bit))

    def _h50(self, op):
        self._set_flag(CY, not (self.psw & (1 << CY)))

    def _h51(self, op):
        self._set_flag(CY, False)

    def _h52(self, op):
        self._set_flag(CY, True)

    # ---- DJNZ ----

    def _h53(self, op):
        self.dptr = self._f16()

    # ---- MOV（direct / Rn / @Ri）----

    def _h54(self, op):
        src = self._f8()
        dst = self._f8()
        self.write_direct(dst, self.read_direct(src))

    def _h55(self, op):
        self.write_direct(self._f8(), self.read_ram(self._ri(0)))

    def _h56(self, op):
        self.write_direct(self._f8(), self.read_ram(self._ri(1)))

    def _h57(self, op):
        self.write_ram(self._ri(0), self.read_direct(self._f8()))

    def _h58(self, op):
        self.write_ram(self._ri(1), self.read_direct(self._f8()))

    def _h59(self, op):
        self.write_ram(self._ri(0), self._f8())

    def _h60(self, op):
        self.write_ram(self._ri(1), self._f8())

    def _h61(self, op):
        self.write_direct(self._f8(), self.iram[self._rn(op)])

    def _h62(self, op):
        self.iram[self._rn(op)] = self.read_direct(self._f8())

    def _h63(self, op):
        self.a = self.iram[self._rn(op)]
        self._set_parity()

    def _h64(self, op):
        self.iram[self._rn(op)] = self.a

    # ---- ALU A（#imm / direct / @Ri / Rn）----

    def _h65(self, op):
        if op == 0xB4:  # CJNE A,#imm,rel
            imm = self._f8()
            off = self._f8()
            self._set_flag(CY, self.a < imm)
            if self.a != imm:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF
        elif op == 0xB5:  # CJNE A,direct,rel（SDCC 编码：B5 而非标准 B0）
            addr = self._f8()
            off = self._f8()
            v = self.read_direct(addr)
            self._set_flag(CY, self.a < v)
            if self.a != v:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF
        elif op == 0xB6:  # CJNE @R0,#imm,rel
            imm = self._f8()
            off = self._f8()
            v = self.read_ram(self._ri(0))
            self._set_flag(CY, v < imm)
            if v != imm:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF
        elif op == 0xB7:  # CJNE @R1,#imm,rel
            imm = self._f8()
            off = self._f8()
            v = self.read_ram(self._ri(1))
            self._set_flag(CY, v < imm)
            if v != imm:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF
        elif op == 0xB0:  # CJNE A,direct,rel
            addr = self._f8()
            off = self._f8()
            v = self.read_direct(addr)
            self._set_flag(CY, self.a < v)
            if self.a != v:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF
        elif op == 0xB1:  # CJNE A,@R0,rel
            off = self._f8()
            v = self.read_ram(self._ri(0))
            self._set_flag(CY, self.a < v)
            if self.a != v:
                if off >= 0x80:
                    off -= 0x100
                self.pc = (self.pc + off) & 0xFFFF

    def _h66(self, op):
        self.write_bit(self._f8(), 0)

    def _h67(self, op):
        self.pc = (self.dptr + self.a) & 0xFFFF

    def _h68(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) | self.a)

    def _h69(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) | self._f8())

    def _h70(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) & self.a)

    def _h71(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) & self._f8())

    def _h72(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) ^ self.a)

    def _h73(self, op):
        addr = self._f8()
        self.write_direct(addr, self.read_direct(addr) ^ self._f8())

    # ---- JMP @A+DPTR / AJMP / ACALL ----

    def _h74(self, op):
        self.pc = (self.dptr + self.a) & 0xFFFF

    def _h75(self, op):
        addr = self._rn(op)
        self.iram[addr] = (self.iram[addr] + 1) & 0xFF

    def _h76(self, op):
        addr = self._rn(op)
        self.iram[addr] = (self.iram[addr] - 1) & 0xFF

    # ---- MOVX / MOVC ----

    def _h77(self, op):
        addr = self._ri(op & 1)
        self.a, self.iram[addr] = self.iram[addr], self.a
        self._set_parity()

    def _h78(self, op):
        addr = self._rn(op)
        self.iram[addr], self.a = self.a, self.iram[addr]
        self._set_parity()

    # ---- 位操作 ----

    def _h79(self, op):
        addr = self._f8()
        off = self._f8()
        v = (self.read_direct(addr) - 1) & 0xFF
        self.write_direct(addr, v)
        if v != 0:
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    def _h80(self, op):
        addr = self._rn(op)
        off = self._f8()
        self.iram[addr] = (self.iram[addr] - 1) & 0xFF
        if self.iram[addr] != 0:
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    # ---- CJNE ----

    def _h81(self, op):
        addr = self._rn(op)
        imm = self._f8()
        off = self._f8()
        v = self.iram[addr]
        self._set_flag(CY, v < imm)
        if v != imm:
            if off >= 0x80:
                off -= 0x100
            self.pc = (self.pc + off) & 0xFFFF

    # ---- MOV（立即数）----

    def _h82(self, op):
        self.iram[self._rn(op)] = self._f8()

    def _h83(self, op):
        self.a = self.read_ram(self._ri(op & 1))
        self._set_parity()

    def _h84(self, op):
        self.write_ram(self._ri(op & 1), self.a)

    def _h85(self, op):
        self._alu(0, self._operand(op))

    def _h86(self, op):
        self._alu(1, self._operand(op))

    def _h87(self, op):
        self._alu(2, self._operand(op))

    def _h88(self, op):
        self._alu(3, self._operand(op))

    def _h89(self, op):
        self._alu(4, self._operand(op))

    def _h90(self, op):
        self._alu(5, self._operand(op))

    # ---- ALU direct（,A / ,#imm）----

    def _h91(self, op):
        # AJMP addr11：行 8/9/A 为 2 KB 块（0/1/2），低 3 位为块内页。
        target = (((op >> 4) - 8) << 11) | ((op & 0x07) << 8) | self._f8()
        self.pc = target & 0xFFFF

    def _h92(self, op):
        # 高 nibble 为页（地址 bits 11-8），低字节为页内偏移。
        self._call(((op & 0xF0) << 4) | self._f8())

    def step(self) -> None:
        op = self.code[self.pc]
        self.pc = (self.pc + 1) & 0xFFFF
        self.instr_count += 1
        h = self._dispatch.get(op)
        if h is None:
            raise ValueError(f"未实现的 opcode {op:#04x} @ {self.pc - 1:#06x}")
        h(op)
        self._tick(CYCLES[op])
        self._check_interrupt()

    def _build_dispatch(self) -> None:
        self._dispatch = {
            0x00: self._h19,
            0x01: self._h92,
            0x02: self._h15,
            0x03: self._h25,
            0x04: self._h8,
            0x05: self._h9,
            0x06: self._h36,
            0x07: self._h37,
            0x08: self._h75,
            0x09: self._h75,
            0x0A: self._h75,
            0x0B: self._h75,
            0x0C: self._h75,
            0x0D: self._h75,
            0x0E: self._h75,
            0x0F: self._h75,
            0x10: self._h33,
            0x11: self._h92,
            0x12: self._h14,
            0x13: self._h26,
            0x14: self._h38,
            0x15: self._h39,
            0x16: self._h40,
            0x17: self._h41,
            0x18: self._h76,
            0x19: self._h76,
            0x1A: self._h76,
            0x1B: self._h76,
            0x1C: self._h76,
            0x1D: self._h76,
            0x1E: self._h76,
            0x1F: self._h76,
            0x20: self._h34,
            0x21: self._h92,
            0x22: self._h17,
            0x23: self._h_rl,   # RL A
            0x24: self._h85,
            0x25: self._h85,
            0x26: self._h85,
            0x27: self._h85,
            0x28: self._h85,
            0x29: self._h85,
            0x2A: self._h85,
            0x2B: self._h85,
            0x2C: self._h85,
            0x2D: self._h85,
            0x2E: self._h85,
            0x2F: self._h85,
            0x30: self._h35,
            0x31: self._h92,
            0x32: self._h18,
            0x33: self._h27,
            0x34: self._h86,
            0x35: self._h86,
            0x36: self._h86,
            0x37: self._h86,
            0x38: self._h86,
            0x39: self._h86,
            0x3A: self._h86,
            0x3B: self._h86,
            0x3C: self._h86,
            0x3D: self._h86,
            0x3E: self._h86,
            0x3F: self._h86,
            0x40: self._h31,
            0x41: self._h92,
            0x42: self._h68,
            0x43: self._h69,
            0x44: self._h88,
            0x45: self._h88,
            0x46: self._h88,
            0x47: self._h88,
            0x48: self._h88,
            0x49: self._h88,
            0x4A: self._h88,
            0x4B: self._h88,
            0x4C: self._h88,
            0x4D: self._h88,
            0x4E: self._h88,
            0x4F: self._h88,
            0x50: self._h32,
            0x51: self._h92,
            0x52: self._h70,
            0x53: self._h71,
            0x54: self._h89,
            0x55: self._h89,
            0x56: self._h89,
            0x57: self._h89,
            0x58: self._h89,
            0x59: self._h89,
            0x5A: self._h89,
            0x5B: self._h89,
            0x5C: self._h89,
            0x5D: self._h89,
            0x5E: self._h89,
            0x5F: self._h89,
            0x60: self._h10,
            0x61: self._h92,
            0x62: self._h72,
            0x63: self._h73,
            0x64: self._h90,
            0x65: self._h90,
            0x66: self._h90,
            0x67: self._h90,
            0x68: self._h90,
            0x69: self._h90,
            0x6A: self._h90,
            0x6B: self._h90,
            0x6C: self._h90,
            0x6D: self._h90,
            0x6E: self._h90,
            0x6F: self._h90,
            0x70: self._h11,
            0x71: self._h92,
            0x72: self._h66,
            0x73: self._h67,
            0x74: self._h3,
            0x75: self._h0,
            0x76: self._h59,
            0x77: self._h60,
            0x78: self._h82,
            0x79: self._h82,
            0x7A: self._h82,
            0x7B: self._h82,
            0x7C: self._h82,
            0x7D: self._h82,
            0x7E: self._h82,
            0x7F: self._h82,
            0x80: self._h16,
            0x81: self._h91,
            0x82: self._h91,
            0x83: self._h43,
            0x84: self._h29,
            0x85: self._h54,
            0x86: self._h55,
            0x87: self._h56,
            0x88: self._h61,
            0x89: self._h61,
            0x8A: self._h61,
            0x8B: self._h61,
            0x8C: self._h61,
            0x8D: self._h61,
            0x8E: self._h61,
            0x8F: self._h61,
            0x90: self._h53,
            0x91: self._h91,
            0x92: self._h47,
            0x93: self._h42,
            0x94: self._h87,
            0x95: self._h87,
            0x96: self._h87,
            0x97: self._h87,
            0x98: self._h87,
            0x99: self._h87,
            0x9A: self._h87,
            0x9B: self._h87,
            0x9C: self._h87,
            0x9D: self._h87,
            0x9E: self._h87,
            0x9F: self._h87,
            0xA0: self._h74,
            0xA1: self._h91,
            0xA2: self._h48,
            0xA3: self._h21,
            0xA4: self._h28,
            0xA5: self._h91,
            0xA6: self._h57,
            0xA7: self._h58,
            0xA8: self._h62,
            0xA9: self._h62,
            0xAA: self._h62,
            0xAB: self._h62,
            0xAC: self._h62,
            0xAD: self._h62,
            0xAE: self._h62,
            0xAF: self._h62,
            0xB0: self._h65,
            0xB1: self._h65,
            0xB2: self._h49,
            0xB3: self._h50,
            0xB4: self._h65,
            0xB5: self._h65,
            0xB6: self._h65,
            0xB7: self._h65,
            0xB8: self._h81,
            0xB9: self._h81,
            0xBA: self._h81,
            0xBB: self._h81,
            0xBC: self._h81,
            0xBD: self._h81,
            0xBE: self._h81,
            0xBF: self._h81,
            0xC0: self._h12,
            0xC1: self._h92,
            0xC2: self._h6,
            0xC3: self._h51,
            0xC4: self._h23,
            0xC5: self._h46,
            0xC6: self._h77,
            0xC7: self._h77,
            0xC8: self._h78,
            0xC9: self._h78,
            0xCA: self._h78,
            0xCB: self._h78,
            0xCC: self._h78,
            0xCD: self._h78,
            0xCE: self._h78,
            0xCF: self._h78,
            0xD0: self._h13,
            0xD1: self._h79,
            0xD2: self._h7,
            0xD3: self._h52,
            0xD4: self._h30,
            0xD5: self._h79,
            0xD6: self._h79,
            0xD7: self._h79,
            0xD8: self._h80,
            0xD9: self._h80,
            0xDA: self._h80,
            0xDB: self._h80,
            0xDC: self._h80,
            0xDD: self._h80,
            0xDE: self._h80,
            0xDF: self._h80,
            0xE0: self._h4,
            0xE1: self._h92,
            0xE2: self._h44,
            0xE3: self._h44,
            0xE4: self._h20,
            0xE5: self._h1,
            0xE6: self._h83,
            0xE7: self._h83,
            0xE8: self._h63,
            0xE9: self._h63,
            0xEA: self._h63,
            0xEB: self._h63,
            0xEC: self._h63,
            0xED: self._h63,
            0xEE: self._h63,
            0xEF: self._h63,
            0xF0: self._h5,
            0xF1: self._h92,
            0xF2: self._h45,
            0xF3: self._h45,
            0xF4: self._h22,
            0xF5: self._h2,
            0xF6: self._h84,
            0xF7: self._h84,
            0xF8: self._h64,
            0xF9: self._h64,
            0xFA: self._h64,
            0xFB: self._h64,
            0xFC: self._h64,
            0xFD: self._h64,
            0xFE: self._h64,
            0xFF: self._h64,
        }

    def _operand(self, op: int) -> int:
        """ALU A,x 的操作数：基码低 nibble 为 4，故 sel = (op & 0x0F) - 4：
        0=#imm, 1=direct, 2=@R0, 3=@R1, 4..11=Rn。"""
        sel = (op & 0x0F) - 4
        if sel == 0:
            return self._f8()
        if sel == 1:
            return self.read_direct(self._f8())
        if sel == 2:
            return self.read_ram(self._ri(0))
        if sel == 3:
            return self.read_ram(self._ri(1))
        return self.iram[self._rn(op)]
