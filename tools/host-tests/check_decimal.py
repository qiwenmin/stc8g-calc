#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
"""BCD 四则运算的精确验收：用 Python decimal（prec=40）算出正确舍入到 9 位的
结果，与固件数学库（经 ctypes 调用 gcc 编译的共享库）逐位比较。

  + −：要求与“9 位正确舍入（ties 远离零）”逐位相同；
  × ÷：内部先舍入到 13 位再舍入到 9 位，极端情形有双舍入，允许 ≤ 1 ulp
      （设计 06 §2 的验收线）；统计实际最差值。
  溢出：|结果| ≥ 1×10^100 → M_OVERFLOW 且目标不变；下溢：舍入后指数 < −99 → 0。

运行：python3 tools/host-tests/check_decimal.py [向量数]
"""

import ctypes
import os
import random
import subprocess
import sys
from decimal import Decimal, ROUND_HALF_UP, getcontext

getcontext().prec = 40
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "src")

M_OK, M_DIV0, M_DOMAIN, M_OVERFLOW = 0, 1, 2, 3


def build():
    so = "/tmp/libbcd_check.so"
    subprocess.check_call([
        "gcc", "-O2", "-shared", "-fPIC", "-Wall", "-I", HERE, "-I", SRC,
        os.path.join(SRC, "bcd.c"), os.path.join(SRC, "bcd_consts.c"), os.path.join(SRC, "calc_math.c"),
        "-o", so])
    return ctypes.CDLL(so)


LIB = build()
BUF = ctypes.c_char * 8                 # c_char 数组的 .raw 直接读写底层内存
LIB.math_err_last.restype = ctypes.c_int


def dec_to_bcd(d):
    """Decimal → (e, m[0..4], s, pad) 8 字节；输入须已是 9 位有效数字的规范形式
    （m[4] 低 nibble 恒 0）。"""
    neg = d < 0
    d = -d if neg else d
    if d == 0:
        return bytes([99, 0, 0, 0, 0, 0, 0, 0])
    s = format(d.scaleb(8 - d.adjusted()), "f")
    assert "." not in s and len(s) == 9, "操作数不是 9 位规范形式: %s" % d
    digits = [int(c) for c in s]
    assert digits[0] != 0
    m = bytes([(digits[i] << 4) | digits[i + 1] for i in range(0, 8, 2)]) + bytes([digits[8] << 4])
    return bytes([d.adjusted() + 99]) + m + bytes([1 if neg else 0, 0])


def bcd_to_dec(b):
    digits = []
    for byte in b[1:5]:
        digits += [byte >> 4, byte & 15]
    digits.append(b[5] >> 4)
    if all(d == 0 for d in digits):
        return Decimal(0)
    s = Decimal("".join(map(str, digits)))
    return (-s if b[6] else s).scaleb(b[0] - 99 - 8)


def round9(x):
    """正确舍入到 9 位有效数字，ties 远离零；返回 (值, 溢出?, 下溢为 0?)"""
    if x == 0:
        return Decimal(0), False, False
    q = +x.scaleb(8 - x.adjusted()).quantize(Decimal(1), rounding=ROUND_HALF_UP).scaleb(x.adjusted() - 8)
    if q.adjusted() > 99:
        return q, True, False
    if q.adjusted() < -99:
        return Decimal(0), False, True
    return q, False, False


def call(fn, a, b):
    a, aovf, _ = round9(a)
    b, bovf, _ = round9(b)
    assert not aovf and not bovf
    ba, bb = BUF(), BUF()
    ba.raw = dec_to_bcd(a)
    bb.raw = dec_to_bcd(b)
    LIB.math_clear_err()
    getattr(LIB, fn)(ctypes.byref(ba), ctypes.byref(bb))
    return ba.raw, dec_to_bcd(a), dec_to_bcd(b), LIB.math_err_last()


def ulp(x):
    return Decimal(1).scaleb(x.adjusted() - 8) if x != 0 else Decimal(1)


def check(op, fn, a, b, stats):
    a, aovf, _ = round9(a)
    b, bovf, _ = round9(b)
    if aovf or bovf:
        return
    got, a9, b9, err = call(fn, a, b)
    stats["n"] += 1
    if op == "/" and b == 0:
        if err != M_DIV0 or got != a9:
            stats["fail"] += 1
            print("FAIL %s / 0: err=%d target changed=%s" % (a, err, got != a9))
        return
    if op == "+":
        exact = a + b
    elif op == "-":
        exact = a - b
    elif op == "x":
        exact = a * b
    else:
        exact = a / b
    want, ovf, _ = round9(exact)
    if ovf:
        if err != M_OVERFLOW or got != a9:
            stats["fail"] += 1
            print("FAIL %s %s %s %s: want overflow, err=%d got=%s changed=%s" % (op, a, op, b, err, bcd_to_dec(got), got != a9))
        return
    if err != M_OK:
        stats["fail"] += 1
        print("FAIL %s %s %s %s: unexpected err=%d" % (op, a, op, b, err))
        return
    g = bcd_to_dec(got)
    if g == want:
        return
    e = abs(g - want) / ulp(want)
    stats["worst"] = max(stats["worst"], e)
    limit = Decimal(0) if op in "+-" else Decimal(1)
    if e > limit:
        stats["fail"] += 1
        print("FAIL %s %s %s %s: got %s want %s (%.3f ulp)" % (op, a, op, b, g, want, e))
    else:
        stats["round2"] += 1


def rand_dec(rng, allow_zero=True):
    while True:
        digits = rng.randint(0, 9)
        if digits == 0:
            if allow_zero:
                return Decimal(0)
            continue
        mant = rng.randint(10 ** (digits - 1), 10 ** digits - 1)
        e = rng.randint(-99 - 8 + (9 - digits), 99 - 8 + (9 - digits)) if rng.random() < 0.8 else rng.randint(-112, 107)
        d = Decimal(mant).scaleb(e - (9 - digits))
        if d == 0 and not allow_zero:
            continue
        return d


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 5000
    rng = random.Random(20260102)
    edge = [Decimal(0), Decimal(1), Decimal(-1), Decimal(2), Decimal(3), Decimal(10), Decimal("1.5"), Decimal("2.5"), Decimal("0.5"),
            Decimal("9.99999999e99"), Decimal("-9.99999999e99"), Decimal("1e-99"), Decimal("-1e-99"), Decimal("5e-99"),
            Decimal("9.99999999e98"), Decimal("5e99"), Decimal("4.99999999e99"), Decimal("1.00000001"),
            Decimal("999999999"), Decimal("0.333333333"), Decimal("123456789"), Decimal("-987654321")]
    stats = {"n": 0, "fail": 0, "worst": Decimal(0), "round2": 0}
    fails = 0
    for op, fn in (("+", "bcd_add"), ("-", "bcd_sub"), ("x", "bcd_mul"), ("/", "bcd_div")):
        st = {"n": 0, "fail": 0, "worst": Decimal(0), "round2": 0}
        for a in edge:
            for b in edge:
                check(op, fn, a, b, st)
        # 随机：同量级、不同量级（指数差 0..40）、恰好 9 位、 ties 附近
        for _ in range(n):
            kind = rng.random()
            if kind < 0.3:
                a, b = rand_dec(rng), rand_dec(rng)
            elif kind < 0.6:   # 指数差大
                a = rand_dec(rng)
                b = rand_dec(rng).scaleb(rng.randint(5, 40) * rng.choice([-1, 1]))
            elif kind < 0.8:   # 接近 ties：a/b·b 之类
                b = rand_dec(rng, False)
                a = b * rand_dec(rng, False)          # 40 位精度内的乘积
            else:
                a = rand_dec(rng)
                b = rand_dec(rng, False)
                if rng.random() < 0.5:
                    b = Decimal("0.5") * b
            if a.adjusted() > 99 or a.adjusted() < -99 or b.adjusted() > 99 or b.adjusted() < -99:
                continue
            check(op, fn, a, b, st)
        print("%s: %d vectors, %d failures, worst %.3f ulp, double-rounded %d" % (op, st["n"], st["fail"], st["worst"], st["round2"]))
        for k in stats:
            stats[k] += st[k] if k != "worst" else 0
        stats["worst"] = max(stats["worst"], st["worst"])
        fails += st["fail"]
    print("total: %d vectors, %d failures" % (stats["n"], fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
