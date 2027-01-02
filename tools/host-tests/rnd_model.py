#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
"""随机数参考模型（与 src/calc_math.c 的 math_random_seed_bcd / math_random / math_random_mix 逐位一致）。
主机测试与模拟器测试用同一模型生成期望序列。

    python3 tools/host-tests/rnd_model.py <整数种子> [个数]
"""
import sys

M = 0xFFFFFFFF


def xs(x):
    x ^= (x << 13) & M
    x ^= x >> 17
    x ^= (x << 5) & M
    return x & M


def bcd_bytes(v):
    """整数 v → bcd_t 的 8 个字节：e, m[0..4], s, pad（值 = D × 10^(e−99−8)，D 9 位，
    m[4] 低 nibble 恒 0）。"""
    d = str(abs(v))
    e = len(d) - 1 + 99
    digits = d.ljust(9, "0")
    m = bytes([(int(digits[i]) << 4) | int(digits[i + 1]) for i in range(0, 8, 2)]) + bytes([int(digits[8]) << 4])
    return bytes([e]) + m + bytes([1 if v < 0 else 0, 0])


def seed_bcd(bs):
    s = 0x9E3779B9
    for b in bs:
        s ^= (b << 24) & M
        s = xs(s)
    return s if s else 0x9E3779B9


def mix(state, v):
    """math_random_mix(v)：开机后第一次按键时把 io_millis() 异或进状态并推进两步
    （v 低字节进 state 最低字节、高字节进次低字节），状态为 0 时兜底 0x9E3779B9。"""
    state ^= (v & 0xFF) | ((v >> 8) << 8)
    state = xs(xs(state))
    return state if state else 0x9E3779B9
def rnd(state):
    digits = 0
    for _ in range(9):
        while True:
            state = xs(state)
            v = state >> 24
            if v < 250:
                break
        digits = digits * 10 + (v % 10)
    return (digits if digits else 0), state   # 值 = digits × 10^-9


if __name__ == "__main__":
    v = int(sys.argv[1]) if len(sys.argv) > 1 else 42
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 8
    st = seed_bcd(bcd_bytes(v))
    out = []
    for _ in range(n):
        dg, st = rnd(st)
        out.append("%09d" % dg)
    print("SEED %d ->" % v, " ".join(out))
