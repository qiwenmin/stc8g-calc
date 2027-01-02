#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
"""按函数统计固件 Flash 占用：对 .pio/build/STC8G1K17/src/*.asm 重新汇编得到带地址的
.lst，按函数标签切分统计字节数（比数源码行准确：8051 指令 1～4 字节）。

    python3 tools/host-tests/size_report.py [前 N 项]
需要先 pio run（允许链接因超限失败，只要有 .asm）。
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
BUILD = os.path.join(ROOT, ".pio", "build", "STC8G1K17")
SDAS = os.path.expanduser("~/.platformio/packages/toolchain-sdcc/bin/sdas8051")


def assemble(asm_text, d):
    path = os.path.join(d, "x.asm")
    open(path, "w", encoding="utf-8").write(asm_text)
    r = subprocess.run([SDAS, "-l", "-o", os.path.join(d, "x.rel"), path],
                       cwd=d, capture_output=True, text=True)
    return r.stderr


def function_sizes(asm_path):
    """返回 {函数标签: 字节数}。库符号在 .asm 里未声明 .globl，补上后再汇编取 .lst。"""
    text = open(asm_path, encoding="utf-8").read()
    with tempfile.TemporaryDirectory() as d:
        err = assemble(text, d)
        missing = set(re.findall(r"<(\w+)> undefined symbol", err))
        if missing:
            text = "".join("\t.globl %s\n" % m for m in sorted(missing)) + text
            assemble(text, d)
        lst = open(os.path.join(d, "x.lst"), encoding="utf-8", errors="replace").read()
    sizes, start, cur = {}, {}, None
    in_code = False
    for ln in lst.split("\n"):
        if re.match(r"^\s*\d+\s+\.area\s", ln):        # 列表中的 .area 行（无地址）：按属性跟踪代码区
            in_code = "(CODE)" in ln
            cur = None
            continue
        m = re.match(r"^\s*[0-9A-F]{6}\s+\d+\s+(_[A-Za-z]\w*):", ln)
        if m:
            cur = m.group(1) if in_code else None   # 数据区的变量标签（DSEG/XSEG…）不是函数
            continue
        m = re.match(r"^\s*(?:u\s+)?([0-9A-F]{6})\s+((?:[0-9A-F]{2} )+)", ln)
        if m and cur:
            addr, nbytes = int(m.group(1), 16), len(m.group(2).split())
            if cur not in start:
                start[cur] = addr
            sizes[cur] = addr + nbytes - start[cur]
    return sizes


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 40
    rows = []
    permod = {}
    for asm in sorted(glob.glob(os.path.join(BUILD, "src", "*.asm"))):
        mod = os.path.basename(asm)[:-4]
        for name, sz in function_sizes(asm).items():
            if sz > 0 and re.match(r"^(_[a-z]\w*|_main|_xs_\w+)$", name) and not name.startswith(("_w_", "_key_bytes", "_colon_words", "_unary_table", "_binop_tab", "_err_names", "_bcd_k", "_bcd_pub", "_bcd_one_c", "_sqrt_tab", "_pow10_tab", "_names", "_const", "_bcd_frac")):
                rows.append((sz, name, mod))
                permod[mod] = permod.get(mod, 0) + sz
    rows.sort(reverse=True)
    print("%6s %-26s %s" % ("bytes", "function", "module"))
    for sz, name, mod in rows[:n]:
        print("%6d %-26s %s" % (sz, name, mod))
    print("functions total: %d B" % sum(r[0] for r in rows))
    print("  " + ", ".join("%s %d" % (k, v) for k, v in sorted(permod.items(), key=lambda x: -x[1])))
    mem = os.path.join(BUILD, "firmware.mem")
    if os.path.exists(mem):
        for ln in open(mem, encoding="utf-8"):
            if "ROM/EPROM/FLASH" in ln or "EXTERNAL RAM" in ln or "Stack starts" in ln:
                print(ln.strip())


main()
