/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * 显示格式化：工程计数法（设计 06 §6.2）。数值为公开 BCD 格式 bcd_t。 */

#pragma once

#include "compat.h"
#include <stdint.h>
#include "bcd.h"

void fmt_value_ndig(const __xdata bcd_t *v, uint8_t ndig);  /* ndig=4 工程计数法，ndig=7 全精度隐藏指数 */
void fmt_str(__code const char *s);   /* 仅用于字符串字面量 */
