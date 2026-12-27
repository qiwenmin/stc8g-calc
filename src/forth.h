/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#include "compat.h"
#include <stdint.h>
#include <stdbool.h>

/* 最小 Forth 解释器 + threaded code 计算器字典。
   解释器：内循环 NEXT 从 code 空间的代码域（CFA 数组）逐个取
   16 位 cell，跳到对应原语（C 函数）；colon 定义以 p_colon 开头，
   执行时把返回地址压入返回栈、继续取下一个 cell，p_exit 弹出返回。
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
