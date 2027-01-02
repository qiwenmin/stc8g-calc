#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
# 主机侧测试一键运行（BCD 数学库、Forth 字典、显示格式化、IO 段码、decimal 精确验收）。
#   tools/host-tests/run.sh [decimal 向量数]
set -e
cd "$(dirname "$0")"
CFLAGS="-O1 -Wall -I. -I../../src"
SRCDIR=../../src
LIB="$SRCDIR/bcd.c $SRCDIR/calc_math.c $SRCDIR/bcd_consts.c"

echo "== test_bcd_math（数学库 vs libm long double）"
gcc $CFLAGS -o /tmp/tb test_bcd_math.c $LIB -lm && /tmp/tb | tail -32

echo "== test_forth（Forth 字典、输入规则、错误处理、随机数）"
gcc $CFLAGS -o /tmp/tf test_forth.c $SRCDIR/forth.c $LIB $SRCDIR/display_fmt.c mock_io.c -lm && /tmp/tf | tail -1

echo "== test_display_fmt（工程计数法显示）"
gcc $CFLAGS -o /tmp/tdf test_display_fmt.c $SRCDIR/display_fmt.c $LIB mock_io.c -lm && /tmp/tdf | tail -1

echo "== test_io（TM1638 段码）"
gcc -O1 -Wall -fcommon -I. -I../../src -o /tmp/tio test_io.c $SRCDIR/io.c stubs.c && /tmp/tio | tail -1

echo "== check_decimal（四则运算 vs Python decimal，正确舍入验收）"
python3 check_decimal.py "${1:-5000}"
