/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#include "compat.h"
#include <stdint.h>
#include <stdbool.h>
#include "bcd.h"

/* 最小 Forth 解释器 + threaded code 计算器字典。
   解释器：内循环 forth_run 从 code 空间的代码域（CFA 数组）逐个取
   16 位函数指针（CFA 数组），跳到对应原语（C 函数）；词条以 NULL CFA 结束。
   无返回栈、无嵌套调用：词条是扁平的
   原语序列，组合靠词条本身编排（见 design/05）。
   字典（词条）与键位表都在 code 空间，运行期不解释文本、不查名字。 */

void forth_init(void);

/* 执行 page 页 key_id 键对应的词条（Fn/S4 长按由 main.c 处理后调用）。 */
void forth_press(uint8_t page, uint8_t key_id);

void forth_refresh(void);            /* 按当前状态刷新显示（错误时保持） */
void forth_preview_full(void);       /* Fn 长按全精度预览 */
void forth_clear_err(void);
bool forth_err_flag(void);
bool forth_input_active(void);
bcd_t forth_stack(uint8_t i);        /* 0=X 1=Y 2=Z 3=T（仅主机测试） */
bcd_t forth_memory(void);            /* 仅主机测试：读单存储器 M */

void wait_ms(unsigned int ms);       /* 供 main.c 与原语共用 */
