/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#include "compat.h"
#include <stdint.h>
#include <stdbool.h>

/* 最小 Forth 解释器 + threaded code 计算器字典。
   解释器：内循环 forth_run 从 code 空间的代码域（CFA 数组）逐个取
   16 位 cell（函数指针），跳到对应原语（C 函数）；词条以 p_exit 结束
   （ip 置 0xFFFF 哨兵退出循环）。无返回栈、无嵌套调用：词条是扁平的
   原语序列，组合靠词条本身编排（见 design/05）。
   字典（词条）与键位表都在 code 空间，运行期不解释文本、不查名字。 */

#if defined(__GNUC__)
typedef uintptr_t fcell;            /* 主机测试：CFA 地址需完整指针宽度 */
#else
typedef uint16_t fcell;             /* 目标机：CFA / 数值地址的 16 位 cell */
#endif

void forth_init(void);

/* 执行 page 页 key_id 键对应的词条（Fn/S4 长按由 main.c 处理后调用）。 */
void forth_press(uint8_t page, uint8_t key_id);

void forth_refresh(void);            /* 按当前状态刷新显示（错误时保持） */
void forth_preview_full(void);       /* Fn 长按全精度预览 */
void forth_clear_err(void);
bool forth_err_flag(void);
bool forth_input_active(void);
float forth_stack(uint8_t i);        /* 0=X 1=Y 2=Z 3=T */

void wait_ms(unsigned int ms);       /* 供 main.c 与原语共用 */
