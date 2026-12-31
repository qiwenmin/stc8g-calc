/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    M_OK = 0,
    M_DIV0,         /* 除零类：E-D0 */
    M_DOMAIN,       /* 域错误：E-B0 */
    M_OVERFLOW      /* 溢出：E-0F */
} math_err;

typedef enum {
    ANG_DEG = 0,
    ANG_RAD,
    ANG_GRAD
} angle_mode;

bool math_finite(float x);            /* x == x 且 |x| < FLT_MAX */
float math_absf(float x);
bool math_is_int(float x);            /* |x| < 32768 且无小数部分 */
int math_trunc(float x);              /* 整数部分，调用方须先 math_is_int */
float math_scale10(float x, int n);   /* x * 10^n，n 有界循环 */
float math_sqrt(float x);             /* 经 LN/EXP 核实现，x >= 0（调用方检查域） */

/* 三角 / 反三角：输入、输出的角度单位由 math_get_angle() 决定。
   出错时返回值未定义，须检查 math_err_last()。
   sin 与 acos 不在本核：由 Forth 词条组合实现
   （sin(x) = cos(x − π/2)；acos(x) = π/2 − asin(x)）。 */
void math_set_angle(angle_mode m);
angle_mode math_get_angle(void);
float math_halfpi(void);               /* 当前单位的直角：90° / π/2 / 100 gon */
float math_cos(float x);
float math_tan(float x);
float math_asin(float x);
float math_atan(float x);

/* 对数 / 指数 / 幂 */
float math_ln(float x);
float math_exp(float x);
float math_pow(float y, float x);     /* y^x */
float math_factorial(float x);        /* x!，x 为非负整数 */

/* 最近一次运算的错误码（M_OK 表示成功）。所有 math_* 函数执行前清零。 */
math_err math_err_last(void);
void math_clear_err(void);              /* 清除错误码 */

/* 随机数：xorshift32 状态（恒非 0），每次调用推进一次。
   math_random_seed(0) 兜底为固定非零常数。math_random 返回 [0, 1) 的
   均匀数（取状态高 24 位除以 2^24）。非密码学用途。 */
void math_random_seed(uint32_t seed);
float math_random(void);
