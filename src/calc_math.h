/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * 计算器数学核（BCD 版，设计 06 §7）。全部函数以公开格式 bcd_t 为参数、
 * 原地更新（a = a OP b / x = f(x)），出错时目标不变，错误码经 math_err_last()
 * 查询；每个函数入口清零。 */

#pragma once

#include "compat.h"
#include "bcd.h"
#include "bcd_consts.h"

typedef enum {
    ANG_DEG = 0,
    ANG_RAD,
    ANG_GRAD
} angle_mode;

/* 角度单位：三角/反三角的输入与输出单位（默认 DEG） */
void math_set_angle(angle_mode m);
angle_mode math_get_angle(void);

/* 四则：a = a OP b。除零报 M_DIV0，溢出报 M_OVERFLOW，a 不变。 */
void bcd_add(__xdata bcd_t *a, __xdata bcd_t *b);
void bcd_sub(__xdata bcd_t *a, __xdata bcd_t *b);
void bcd_mul(__xdata bcd_t *a, __xdata bcd_t *b);
void bcd_div(__xdata bcd_t *a, __xdata bcd_t *b);

/* 一元函数：x = f(x)。域错误 M_DOMAIN、溢出 M_OVERFLOW、TAN 奇点 M_DIV0。 */
void bcd_sqrt(__xdata bcd_t *x);
void bcd_sin(__xdata bcd_t *x);
void bcd_cos(__xdata bcd_t *x);
void bcd_tan(__xdata bcd_t *x);
void bcd_asin(__xdata bcd_t *x);
void bcd_atan(__xdata bcd_t *x);
void bcd_ln(__xdata bcd_t *x);
void bcd_log10(__xdata bcd_t *x);       /* ln(x)/ln10，13 位中间精度 */
void bcd_exp(__xdata bcd_t *x);
void bcd_exp10(__xdata bcd_t *x);       /* 10^x = exp(x·ln10)，13 位中间精度 */
void bcd_factorial(__xdata bcd_t *x);
void bcd_inv(__xdata bcd_t *x);         /* 1/x，x = 0 → M_DIV0 */
void bcd_sq(__xdata bcd_t *x);          /* x² */

/* 幂与根：y = y^x；root：y = y^(1/x)。调用方负责域检查
   （负底非整数次幂、0 的负次幂、根指数 0 等，见 forth.c pow_root_core）。 */
void bcd_pow(__xdata bcd_t *y, __xdata bcd_t *x);
void bcd_root(__xdata bcd_t *y, __xdata bcd_t *x);

/* 取整/取小数/绝对值（原地） */
void bcd_int(__xdata bcd_t *x);
void bcd_frac(__xdata bcd_t *x);
void bcd_abs(__xdata bcd_t *x);
bool bcd_is_int(const __xdata bcd_t *x);
bool bcd_is_odd_int(const __xdata bcd_t *x);

/* 常数：r = 1、r = π / e（idx = BCD_K_PI / BCD_K_E）、当前单位的直角（90/π/2/100） */
void bcd_one(__xdata bcd_t *r);
void bcd_const(__xdata bcd_t *r, uint8_t idx);
void bcd_halfpi(__xdata bcd_t *r);

math_err math_err_last(void);
void math_clear_err(void);

/* 随机数：xorshift32（设计 04）。math_random 产生 [0, 1) 内 9 位十进制均匀数；
   math_random_seed_bcd 以 x 的 8 个字节做滚动哈希作种子（含符号）；
   math_random_mix 由 main.c 在开机后第一次按键时混入按键时刻（上电种子是常数，
   没有这一步每次开机的序列都相同）。
   种子 0 兜底为固定非零常数。非密码学用途。 */
void math_random_seed(uint32_t seed);
void math_random_seed_bcd(const __xdata bcd_t *x);
void math_random(__xdata bcd_t *r);
void math_random_mix(uint16_t v);         /* 开机后第一次按键时混入 io_millis() */
