# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
Import("env")

# PlatformIO 的 intel_mcs51 平台只把 build_flags 传给编译器（CCFLAGS），不传给链接器。
# SDCC 要求编译与链接使用相同的调用约定：--stack-auto 决定参数走栈还是走 _PARM_ 静态区，
# 并且决定链接哪个库（small/mcs51.lib 还是 small-stack-auto/mcs51.lib）。
# 不透传会导致 --stack-auto 编译的代码链接到非 stack-auto 的库，浮点函数读错参数
# （表现为 ___fsmul/___fs2sint 等返回垃圾值，仅硬件可复现，主机测试无法发现）。
# 注意：必须用 post: 脚本——pre: 阶段平台的 main.py 还未解析 BUILD_FLAGS，CCFLAGS 为空。
for flag in env.get("CCFLAGS", []):
    s = str(flag)
    if s in ("--stack-auto", "--xstack", "--norecover") or s.startswith("--model-"):
        env.Append(LINKFLAGS=[s])
