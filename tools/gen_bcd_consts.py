#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
"""生成 BCD 数学库的常数表 src/bcd_consts.h / src/bcd_consts.c。

全部常数以 13 位工作精度（设计 06 §3.2，9 位 + 4 位保护位）存放，用 Python decimal
（prec=60）计算；π 用 Machin 公式，三角常数用半角公式 + 开方推出，
不依赖 mpmath。运行：

    python3 tools/gen_bcd_consts.py            # 写回 src/
    python3 tools/gen_bcd_consts.py --check    # 只校验，不写（CI 用）

手改 bcd_consts.* 会在下次生成时被覆盖。
"""

import math
import os
import sys
from decimal import ROUND_DOWN, ROUND_HALF_EVEN, Decimal, getcontext

getcontext().prec = 40

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")


def atan_inv(n):
    """atan(1/n)，泰勒级数（n ≥ 5 时收敛很快）。"""
    x = Decimal(1) / n
    x2 = x * x
    s = Decimal(0)
    k = 0
    while True:
        term = x / (2 * k + 1)
        if k % 2 == 0:
            s += term
        else:
            s -= term
        if term < Decimal(10) ** -55:
            return s
        x *= x2
        k += 1


PI = 16 * atan_inv(5) - 4 * atan_inv(239)
E = Decimal(1).exp()
LN2 = Decimal(2).ln()
LN10 = Decimal(10).ln()


def half_sin_cos(sin_h, cos_h):
    """由 sin θ、cos θ 求 sin(θ/2)、cos(θ/2)。"""
    return ((1 - cos_h) / 2).sqrt(), ((1 + cos_h) / 2).sqrt()


S45 = C45 = (Decimal(1) / 2).sqrt()      # sin(π/4) = cos(π/4) = √(1/2)
S8, C8 = half_sin_cos(S45, C45)       # π/8
S16, C16 = half_sin_cos(S8, C8)       # π/16
S32, C32 = half_sin_cos(S16, C16)     # π/32


def q16(v):
    """量化到 13 位有效数字（四舍五入）。"""
    if v == 0:
        return Decimal(0)
    return +v.scaleb(15 - v.adjusted()).quantize(Decimal(1)).scaleb(v.adjusted() - 15)


    return +v.scaleb(11 - v.adjusted()).quantize(Decimal(1)).scaleb(v.adjusted() - 11)


def cody(v, int_digits, rounding=ROUND_HALF_EVEN):
    """Cody-Waite 高段：保留 int_digits 位有效数字，其余为 0。"""
    return +v.scaleb(int_digits - 1 - v.adjusted()).quantize(Decimal(1), rounding=rounding).scaleb(v.adjusted() - int_digits + 1)


# Cody-Waite 高段：周期/直角的高段取**下近似**（ROUND_DOWN），使 trunc(x/hi) ≥ floor(x/period)，
# 商只会偏大不会偏小（见 calc_math.c trig_common）；ln2 的高段按就近舍入即可。
PER_RAD_HI = cody(2 * PI, 7, ROUND_DOWN)   # 7 位：q ≤ 6 位时 q·hi 在 13 位内精确
QUA_RAD_HI = cody(PI / 2, 9, ROUND_DOWN)
LN2_HI = cody(LN2, 11)

# 名称, 值, 注释。顺序即下标，数组须连续（K_SIN 等按范围使用）。
CONSTS = [
    ("K_ONE", Decimal(1), "1"),
    ("K_TWO", Decimal(2), "2"),
    ("K_LN2", LN2, "ln 2"),
    ("K_LN2_HI", LN2_HI, "ln2 高段（11 位，乘 |k| ≤ 333 精确）"),
    ("K_LN2_LO", LN2 - LN2_HI, "ln2 − K_LN2_HI"),
    ("K_LN10", LN10, "ln 10"),
    ("K_EXP_MAX", 100 * LN10, "ln(10^100)：EXP 溢出门限"),
    ("K_EXP_MIN", LN10 * -100 + Decimal(5).ln(), "ln(5×10^-100)：EXP 下溢门限"),
    ("K_PER_DEG", Decimal(360), "DEG 周期"),
    ("K_PER_DEG_LO", Decimal(0), "DEG 周期低段"),
    ("K_PER_RAD", PER_RAD_HI, "RAD 周期高段 2π_hi（7 位，下近似；q ≤ 6 位时乘积在 13 位内精确）"),
    ("K_PER_RAD_LO", 2 * PI - PER_RAD_HI, "RAD 周期低段 2π − 2π_hi"),
    ("K_PER_GRAD", Decimal(400), "GRAD 周期"),
    ("K_PER_GRAD_LO", Decimal(0), "GRAD 周期低段"),
    ("K_QUA_DEG", Decimal(90), "DEG 直角"),
    ("K_QUA_DEG_LO", Decimal(0), "DEG 直角低段"),
    ("K_QUA_RAD", QUA_RAD_HI, "RAD 直角高段 π/2_hi（9 位，下近似）"),
    ("K_QUA_RAD_LO", PI / 2 - QUA_RAD_HI, "RAD 直角低段 π/2 − π/2_hi"),
    ("K_QUA_GRAD", Decimal(100), "GRAD 直角"),
    ("K_QUA_GRAD_LO", Decimal(0), "GRAD 直角低段"),
    ("K_TORAD_DEG", PI / 180, "DEG → rad"),
    ("K_TORAD_RAD", Decimal(1), "RAD → rad"),
    ("K_TORAD_GRAD", PI / 200, "GRAD → rad"),
    ("K_RAD2ANG_DEG", 180 / PI, "rad → DEG"),
    ("K_RAD2ANG_RAD", Decimal(1), "rad → RAD"),
    ("K_RAD2ANG_GRAD", 200 / PI, "rad → GRAD"),
    ("K_ATAN0_T", S8 / C8, "tan(π/8)"),
    ("K_ATAN0_A", PI / 8, "π/8"),
    ("K_ATAN1_T", S16 / C16, "tan(π/16)"),
    ("K_ATAN1_A", PI / 16, "π/16"),
    ("K_ATAN2_T", S32 / C32, "tan(π/32)"),
    ("K_ATAN2_A", PI / 32, "π/32"),
    ("K_SQRT10", Decimal(10).sqrt(), "√10（sqrt 奇指数初值）"),
    ("K_1EM14", Decimal(10) ** -14, "TAN 奇点阈 |cos| < 1e-14"),
]
# 级数系数（自最高次起，Horner 顺序）。下标即幕次：
#   sin(r)/r  = Σ (-1)^k r^2k / (2k+1)!，k = 5..0
#   cos(r)    = Σ (-1)^k r^2k / (2k)!，  k = 5..0
#   exp(r)     = Σ r^k / k!，          k = 8..0
#   ln(1+z)/(2z) = Σ z^2k / (2k+1)，    k = 8..0（系数 2/(2k+1)）
#   atan(x)/x = Σ (-1)^k x^2k / (2k+1)，k = 4..0
for k in range(5, -1, -1):       # sin 至 r^11：|r| ≤ π/4，余项 r^13/13! ≤ 7e-12
    CONSTS.append(("KSIN%d" % k, Decimal((-1) ** k) / math.factorial(2 * k + 1), "sin: 1/%d!" % (2 * k + 1)))
for k in range(5, -1, -1):       # cos 至 r^10，余项 r^12/12! ≤ 1.2e-10
    CONSTS.append(("KCOS%d" % k, Decimal((-1) ** k) / math.factorial(2 * k), "cos: 1/%d!" % (2 * k)))
for k in range(8, -1, -1):       # exp 级数至 r^8：|r| ≤ ln2/2，余项 r^9/9! ≤ 1.6e-10
    CONSTS.append(("KEXP%d" % k, Decimal(1) / math.factorial(k), "exp: 1/%d!" % k))
for k in range(8, -1, -1):       # ln 至 z^17：z ≤ 1/3，余项 2z^19/19 ≤ 1.1e-10
    CONSTS.append(("KLN%d" % k, Decimal(2) / (2 * k + 1), "ln: 2/%d" % (2 * k + 1)))
for k in range(4, -1, -1):      # atan 至 x^8（x ≤ tan(π/32)），余项 x^11/11 ≤ 8e-12
    CONSTS.append(("KATAN%d" % k, Decimal((-1) ** k) / (2 * k + 1), "atan: 1/%d" % (2 * k + 1)))

# 公开 9 位常数（bcd_t：e, m[0..4], s, pad）
PUB = [("BCD_PI", PI), ("BCD_E", E)]


def digit_string(q, n):
    """正数 q 的前 n 位有效数字（四舍五入到 n 位）。"""
    if q == 0:
        return [0] * n, 0
    q = +q.scaleb(n - 1 - q.adjusted()).quantize(Decimal(1)).scaleb(q.adjusted() - n + 1)
    return [int(c) for c in format(q.scaleb(n - 1 - q.adjusted()), "f").replace(".", "")[:n]], q.adjusted()


def wbcd_fields(v):
    """13 位工作格式：b[0..12]、e、s。"""
    neg = v < 0
    digits, e = digit_string(-v if neg else v, 13)
    return digits, e, 1 if neg else 0


def bcd_fields(v):
    """公开 9 位格式：e（偏置 99）、m[0..4]（高 nibble 在前，m[4] 低 nibble 恒 0）、s。"""
    neg = v < 0
    digits, e = digit_string(-v if neg else v, 9)
    m = [(digits[i] << 4) | digits[i + 1] for i in range(0, 8, 2)] + [digits[8] << 4]
    return e + 99, m, 1 if neg else 0


def fmt(d):
    return "{" + ",".join(str(x) for x in d) + "}"


def render():
    names = [c[0] for c in CONSTS]
    h = ["/* SPDX-License-Identifier: GPL-3.0-only",
         " * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */",
         "#pragma once", "",
         "/* 由 tools/gen_bcd_consts.py 生成，勿手改：BCD 数学库常数下标。 */",
         "enum {"]
    h += ["    %s," % n for n in names]
    h += ["    K_COUNT", "};", "",
          "extern __code const wbcd_t bcd_k[K_COUNT];",
          "",
          "/* 公开 9 位常数（π、e）的下标 */", "enum { BCD_K_PI, BCD_K_E, BCD_K_COUNT };",
          "extern __code const bcd_t bcd_pub[BCD_K_COUNT];", ""]
    c = ["/* SPDX-License-Identifier: GPL-3.0-only",
         " * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */",
         "",
         "/* 由 tools/gen_bcd_consts.py 生成，勿手改。",
         " * 13 位工作精度常数（设计 06 §7.8）：{ 13 位数字, 十进制指数, 符号 }。 */",
         '#include "bcd.h"', '#include "bcd_consts.h"', "",
         "__code const wbcd_t bcd_k[K_COUNT] = {"]
    for name, val, note in CONSTS:
        d, e, s = wbcd_fields(val)
        c.append("    /* %-2d %-13s %s */ { %s, %d, %d }," % (names.index(name), name, note, fmt(d), e, s))
    c += ["};", "", "__code const bcd_t bcd_pub[BCD_K_COUNT] = {"]
    for name, val in PUB:
        e, m, sg = bcd_fields(val)
        c.append("    /* %s */ { %d, %s, %d }," % (name, e, fmt(m), sg))
    c += ["};", ""]
    return "\n".join(h), "\n".join(c)


def main():
    h, c = render()
    changed = False
    for name, text in (("bcd_consts.h", h), ("bcd_consts.c", c)):
        path = os.path.join(SRC, name)
        old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
        if old != text:
            changed = True
            if "--check" in sys.argv:
                print("%s 需要重新生成" % name)
            else:
                open(path, "w", encoding="utf-8").write(text)
                print("已写入 %s" % path)
    return 1 if (changed and "--check" in sys.argv) else 0


if __name__ == "__main__":
    sys.exit(main())
