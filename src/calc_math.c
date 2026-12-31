/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "compat.h"
#include "calc_math.h"
#include <stdint.h>

/* 常数（float 字面量） */
#define PI      3.14159265f
#define TWO_PI  6.2831855f
#define TWO_PI_HI 6.28125f        /* 2π 的高位部分：二进制尾数低位为 0，乘整数 q 无舍入 */
#define TWO_PI_LO 0.001935307179586f    /* 2π − TWO_PI_HI（满精度） */
#define HALF_PI 1.5707963f
#define LN2     0.69314718f
#define LN2_HI  0.693145751953125f   /* ln2 的高 16 位尾数（低位为 0） */
#define LN2_LO  0.0000014286067271f  /* ln2 − LN2_HI */
#define LN10    2.3025851f
#define DEG2RAD 0.017453292f
#define GRAD2RAD 0.015707963f
#define RAD2DEG 57.2957795f
#define RAD2GRAD 63.6619772f

static angle_mode cur_angle = ANG_DEG;
static math_err last_err;

/* float 的位模式（指数域判定用） */
static uint32_t fbits(float x) { union { float f; uint32_t u; } v; v.f = x; return v.u; }

bool math_finite(float x) {
    /* 有限 ⟺ 指数域不是全 1（同时排除 Inf 与 NaN）；一次整数位比较，
       替代三条浮点比较，并规避 SDCC 优化器对 && 链的误编译警告 */
    return (fbits(x) & 0x7F800000u) != 0x7F800000u;
}

float math_absf(float x) { return (x < 0.0f) ? -x : x; }
/* |x| >= 2^15（指数域 >= 142）：16 位 int 的 float→int 转换越界判定，
   用位模式一次整数比较替代浮点比较（SDCC 浮点比较代码很贵） */
static bool f_abs_ge_2p15(float x) { return (fbits(x) & 0x7F800000u) >= 0x47000000u; }
/* |x| >= 128（指数域 >= 134） */
static bool f_abs_ge_128(float x) { return (fbits(x) & 0x7F800000u) >= 0x43000000u; }

/* x 是否为 16 位可表示的整数（|x| < 32768 且无小数部分）。
   16 位 int 的 float→int 转换对越界值未定义，先按范围判定再转换。 */
bool math_is_int(float x) {
    if (f_abs_ge_2p15(x)) return false;
    return x == (float)(int)x;
}
/* x 的整数部分（调用方须先 math_is_int；越界防御性返回 0，避免未定义转换） */
int math_trunc(float x) {
    if (f_abs_ge_2p15(x)) return 0;
    return (int)x;
}

float math_scale10(float x, int n) {
    int i;
    for (i = 0; i < n; i++) x = x * 10.0f;
    for (i = 0; i > n; i--) x = x / 10.0f;
    return x;
}

/* √x = EXP(0.5·LN(x))：复用 LN/EXP 核，省掉独立的牛顿迭代（约 0.8 KB）。
   精度约 5e-6（4 位显示无感）。x ≤ 0 返回 0（调用方负责域检查）。 */
float math_sqrt(float x) {
    float l;
    last_err = M_OK;
    if (x < 0.0f) { last_err = M_DOMAIN; return 0.0f; }
    if (x == 0.0f) return 0.0f;
    l = math_ln(x);
    if (last_err != M_OK) return 0.0f;
    return math_exp(l * 0.5f);
}

void math_set_angle(angle_mode m) { cur_angle = m; }
angle_mode math_get_angle(void) { return cur_angle; }

/* ---------------- 内部核（弧度） ---------------- */

/* cos 核：|x| <= pi/2，泰勒 7 项（最高 x^14），余项 < 1e-10。
   只保留 cos 一个核：sin(x) = cos(x − π/2) 由 Forth 词条实现。 */
static float cos_core(float x) {
    float x2, sum;
    uint8_t n;
    /* Horner：系数 (-1)^k/(2k)!，自最高次起逐次 sum = sum*x² + c[k]，
       每迭代一次浮点乘法（旧比值递推需两次）；7 项余项 < 1e-10。 */
    static __code const float coef[8] = {
        -1.0f/87178291200.0f, 1.0f/479001600.0f, -1.0f/3628800.0f, 1.0f/40320.0f,
        -1.0f/720.0f, 1.0f/24.0f, -1.0f/2.0f, 1.0f
    };
    x2 = x * x;
    sum = coef[0];
    for (n = 1; n < 8; n++) sum = sum * x2 + coef[n];
    return sum;
}

/* atan 核（弧度）：
   1. |x| > 1 时 atan(x) = pi/2 − atan(1/x)
   2. 半角公式 atan(x) = 2·atan(x / (1 + sqrt(1+x²))) 迭代 2 次压到 |x| ≤ 0.3
   3. 泰勒 6 项，再乘 4。sqrt 复用 math_sqrt（LN+EXP），比内联牛顿除法便宜 */
static float atan_core(float x) {
    bool neg = false, invert = false;
    float x2, q, r;
    uint8_t n;
    if (x < 0.0f) { neg = true; x = -x; }
    if (x > 1.0f) { x = 1.0f / x; invert = true; }
    for (n = 0; n < 2; n++) {
        x = x / (1.0f + math_sqrt(1.0f + x * x));
    }
    x2 = x * x;
    /* Horner：atan(x) = x·(1 − x²/3 + x⁴/5 − … − x¹⁰/11)，自最高次起逐次
       q = q*x² + c[k]，每迭代一次浮点乘法（旧递推需两次）。系数已含因子 4，
       末尾只需一次乘法 r = x*q。 */
    {
        static __code const float coef[6] = {
            -4.0f/11.0f, 4.0f/9.0f, -4.0f/7.0f, 4.0f/5.0f, -4.0f/3.0f, 4.0f
        };
        q = coef[0];
        for (n = 1; n < 6; n++) q = q * x2 + coef[n];
        r = x * q;
    }
    if (invert) r = HALF_PI - r;
    return neg ? -r : r;
}

/* 弧度 → 当前角度单位 */
static float rad_to_angle(float r) {
    if (cur_angle == ANG_RAD) return r;
    return r * ((cur_angle == ANG_GRAD) ? RAD2GRAD : RAD2DEG);
}

/* 当前单位的直角（π/2）：90° / π/2 / 100 gon。供 reduce_cos、math_tan
   与 Forth 的 sin/acos 组合词条共用。 */
float math_halfpi(void) {
    if (cur_angle == ANG_RAD) return HALF_PI;
    return (cur_angle == ANG_GRAD) ? 100.0f : 90.0f;
}

/* 周期/转弧度系数表：按 cur_angle 索引 */
static __code const float ang_period[3] = { 360.0f, TWO_PI, 400.0f };
static __code const float ang_torad[3]  = { DEG2RAD, 1.0f, GRAD2RAD };

/* 单次归约：x（商 < 2^24）减 qi·period（RAD 用 Cody-Waite hi/lo）。
   乘法舍入残差至多一个 period（DEG/GRAD ≤256 < period；RAD ≤4.1 < 2π），
   单次 if 修正即可 */
static float mod_sub(float x, float period, bool rad) {
    int qi = (int)(x / period);
    float qf = (float)qi;
    if (rad) { x -= qf * TWO_PI_HI; x -= qf * TWO_PI_LO; }
    else x -= qf * period;
    if (x >= period) x -= period;
    if (x < 0.0f) x += period;
    return x;
}

/* x (>= 0) mod period，结果在 [0, period)。先按 2^24 缩放使商 < 2^24
   （(float)商 精确、float→int 转换安全），再逐次乘回 2^24 并归约。
   |x| < period·2^24 时与直接相减等价；超大 x 恒在 [0, period) 内、不产生
   inf/NaN，残差精度受 float 舍入影响（输入本身已是 24 位尾数）。 */
static float mod_period(float x, float period, bool rad) {
    int shifts = 0;
    while (x >= period * 16777216.0f) { x *= (1.0f / 16777216.0f); shifts++; }
    x = mod_sub(x, period, rad);
    while (shifts--) x = mod_sub(x * 16777216.0f, period, rad);
    return x;
}

/* cos(x)：cos 为偶函数取绝对值；按 period 归约到 [0, period)，
   再利用 cos(period − x) = −cos(x)、cos(period/2 − x) = −cos(x) 折叠到 [0, π/2]。 */
static float reduce_cos(float x) {
    float period, half, r;
    uint8_t a = (uint8_t)cur_angle;
    bool neg = false;
    if (x < 0.0f) x = -x;                  /* cos(−x) = cos(x) */
    period = ang_period[a];
    half = period * 0.5f;
    x = mod_period(x, period, a == ANG_RAD);
    if (x > half) x = period - x;          /* [0, half] */
    if (x > math_halfpi()) { x = half - x; neg = true; }  /* [0, π/2] */
    r = x * ang_torad[a];
    return neg ? -cos_core(r) : cos_core(r);
}

float math_cos(float x) {
    last_err = M_OK;
    return reduce_cos(x);
}

float math_tan(float x) {
    float c;
    last_err = M_OK;
    c = reduce_cos(x);
    if (math_absf(c) < 1e-6f) { last_err = M_DIV0; return 0.0f; }   /* 奇点：90° 奇数倍等 */
    return reduce_cos(x - math_halfpi()) / c;   /* sin(x) = cos(x − π/2) */
}

float math_atan(float x) {
    last_err = M_OK;
    return rad_to_angle(atan_core(x));
}

static float asin_rad(float x) {
    /* asin(x) = atan(x / sqrt(1 - x^2))；|x| 接近 1 时直接取 pi/2 */
    if (x >= 1.0f) return HALF_PI;
    if (x <= -1.0f) return -HALF_PI;
    return atan_core(x / math_sqrt(1.0f - x * x));
}

float math_asin(float x) {
    last_err = M_OK;
    if (x < -1.0f || x > 1.0f) { last_err = M_DOMAIN; return 0.0f; }
    return rad_to_angle(asin_rad(x));
}

/* ---------------- 对数 / 指数 ---------------- */

/* ln 核：f ∈ [1,2)，z = (f-1)/(f+1) ∈ [0, 1/3)，ln(f) = 2*(z + z^3/3 + ... + z^15/15) */
static float ln_core(float f) {
    float z, z2, p;
    uint8_t n;
    /* Horner：ln(f) = z·(2 + 2z²/3 + … + 2z¹²/13)，自最高次起逐次
       p = p*z² + c[k]，每迭代一次浮点乘法（旧递推需两次）。系数已含因子 2，
       末尾只需一次乘法 return z*p。7 项余项 1.5e-8。 */
    static __code const float coef[7] = {
        2.0f/13.0f, 2.0f/11.0f, 2.0f/9.0f, 2.0f/7.0f,
        2.0f/5.0f, 2.0f/3.0f, 2.0f
    };
    z = (f - 1.0f) / (f + 1.0f);
    z2 = z * z;
    p = coef[0];
    for (n = 1; n < 7; n++) p = p * z2 + coef[n];
    return z * p;
}

float math_ln(float x) {
    union { float f; uint32_t u; } v;
    int k;
    last_err = M_OK;
    if (x <= 0.0f) { last_err = M_DOMAIN; return 0.0f; }
    /* 直接从 float 位模式取指数：x = m·2^k，m ∈ [1,2)。IEEE-754: 指数域 = k+127 */
    v.f = x;
    k = (int)((v.u >> 23) & 0xFF) - 127;
    v.u = (v.u & 0x807FFFFFu) | 0x3F800000u;      /* 保留符号位与尾数，指数置 127（即 2^0） */
    return (float)k * LN2 + ln_core(v.f);
}

/* exp 核：x = k*ln2 + r, r ∈ [-0.35, 0.35]；e^r 用 Horner 求值（至 r⁷/7!）；再乘 2^k */
static float exp_core(float x) {
    float r, sum;
    int k;
    /* |x| >= 128 时 x/LN2 超出 16 位 int 转换范围（未定义）；128..90 之间
       仍由下方 k>127 / k<-127 分支报错，行为不变。 */
    if (f_abs_ge_128(x)) { last_err = M_OVERFLOW; return 0.0f; }
    k = (int)(x / LN2 + (x >= 0.0f ? 0.5f : -0.5f));     /* round */
    /* Cody-Waite：k*ln2 拆成 hi（尾数低位为 0，乘整数无舍入）+ lo 两次相减 */
    r = x - (float)k * LN2_HI;
    r = r - (float)k * LN2_LO;
    /* Horner：e^r = 1 + r + r²/2! + … + r⁷/7!，自最高次起逐次 sum = sum*r + c[k]，
       每迭代一次浮点乘法（旧递推需两次）。|r| ≤ 0.35 时余项 5.6e-9。
       循环变量用 uint8_t、系数从 __code 表读：SDCC 4.4 在 --stack-auto + --nogcse 下
       把 int 循环变量 n 与比较常量 9 分配到同一栈槽，(float)n 读到垃圾值使 sum 变 NaN。 */
    {
        static __code const float coef[8] = {
            1.0f/5040.0f, 1.0f/720.0f, 1.0f/120.0f, 1.0f/24.0f,
            1.0f/6.0f, 1.0f/2.0f, 1.0f, 1.0f
        };
        uint8_t i;
        sum = coef[0];
        for (i = 1; i < 8; i++) sum = sum * r + coef[i];
    }
    if (k > 127 || k < -127) { last_err = M_OVERFLOW; return 0.0f; }
    /* 2^k 直接构造 float 位模式（指数域 = k+127），一次乘法 */
    {
        union { float f; uint32_t u; } pk;
        pk.u = (uint32_t)(k + 127) << 23;
        return sum * pk.f;
    }
}

float math_exp(float x) {
    float r;
    last_err = M_OK;
    r = exp_core(x);
    if (last_err != M_OK) return 0.0f;
    if (!math_finite(r)) { last_err = M_OVERFLOW; return 0.0f; }
    return r;
}

/* y^x */
/* y^x。调用方负责：负底非整数次幂（E-B0）。此处处理 x=0 → 1（含 0^0），
   y=0 且 x<0 → E-D0，y=0 且 x>0 → 0，负底整数次幂按奇偶定号，其余 EXP(x·LN y)。 */
float math_pow(float y, float x) {
    float l, r;
    int xi;
    last_err = M_OK;
    if (x == 0.0f) return 1.0f;
    if (y == 0.0f) {
        if (x < 0.0f) { last_err = M_DIV0; return 0.0f; }
        return 0.0f;
    }
    if (y < 0.0f) {
        /* 负底须整数次幂（pow_root_core 已先行检查，此处兜底，避免对
           大/非整数次幂做未定义的 float→int 截断） */
        if (!math_is_int(x)) { last_err = M_DOMAIN; return 0.0f; }
        xi = math_trunc(x);
        l = math_ln(-y);
        if (last_err != M_OK) return 0.0f;
        r = math_exp((float)xi * l);
        if (last_err != M_OK) return 0.0f;
        return (xi & 1) ? -r : r;
    }
    l = math_ln(y);
    if (last_err != M_OK) return 0.0f;
    return math_exp(l * x);
}

/* x!：x 须为非负整数（否则 E-B0），0! = 1。累乘到 float 溢出为止
   （34! ≈ 2.95e38 可表示，35! 溢出 → E-0F）。上限 200 防止无界循环。 */
float math_factorial(float x) {
    float r = 1.0f;
    uint8_t n, i;
    last_err = M_OK;
    if (x < 0.0f || !math_is_int(x)) { last_err = M_DOMAIN; return 0.0f; }
    if (x > 200.0f) { last_err = M_OVERFLOW; return 0.0f; }  /* 先判界再截 uint8_t：256 被截成 0 会误返回 1 */
    n = math_trunc(x);
    if (n > 200) { last_err = M_OVERFLOW; return 0.0f; }
    for (i = 2; i <= n; i++) {
        r = r * (float)i;
        if (!math_finite(r)) { last_err = M_OVERFLOW; return 0.0f; }
    }
    return r;
}

math_err math_err_last(void) { return last_err; }
void math_clear_err(void) { last_err = M_OK; }

/* ---------------- 随机数：xorshift32 ---------------- */
/* 状态按 4 个 uint8_t 存放（rs0 最低字节），三条移位全部手写成字节运算：
   SDCC 的 16/32 位移位序列在组合表达式里依赖残留进位（实测
   `(ohi<<13) | (olo>>3)` 在目标机上算错，主机 gcc 却正确），
   字节运算则逐条可核。低位质量差，只取高 24 位。
   种子 0 是吸收态，兜底为固定非零常数。 */
static uint8_t rs0, rs1, rs2, rs3;

void math_random_seed(uint32_t seed) {
    uint32_t v = seed ? seed : 0x9E3779B9u;
    rs0 = (uint8_t)v;
    rs1 = (uint8_t)(v >> 8);
    rs2 = (uint8_t)(v >> 16);
    rs3 = (uint8_t)(v >> 24);
}

/* x ^= x << 13：新字节 1 取旧字节 0 的低 3 位，新字节 2 取旧字节 0 的
   高 5 位与旧字节 1 的低 3 位，依次类推（见设计 04 §3） */
static void xs_shl13(void) {
    uint8_t b0 = rs0, b1 = rs1, b2 = rs2;
    rs1 ^= (uint8_t)(b0 << 5);
    rs2 ^= (uint8_t)((b0 >> 3) | (b1 << 5));
    rs3 ^= (uint8_t)((b1 >> 3) | (b2 << 5));
}

/* x ^= x >> 17：只剩新字节 0、1（旧字节 2、3 的高位部分），字节 2、3 不变 */
static void xs_shr17(void) {
    rs0 ^= (uint8_t)((rs2 >> 1) | (rs3 << 7));
    rs1 ^= (uint8_t)(rs3 >> 1);
}

/* x ^= x << 5 */
static void xs_shl5(void) {
    uint8_t b0 = rs0, b1 = rs1, b2 = rs2;
    rs0 ^= (uint8_t)(b0 << 5);
    rs1 ^= (uint8_t)((b0 >> 3) | (b1 << 5));
    rs2 ^= (uint8_t)((b1 >> 3) | (b2 << 5));
    rs3 ^= (uint8_t)((b2 >> 3) | (rs3 << 5));
}

float math_random(void) {
    xs_shl13();
    xs_shr17();
    xs_shl5();
    /* 高 24 位 / 2^24：((rs3<<8)|rs2 + rs1/256) / 65536，只用已链接的浮点运算 */
    return ((float)(((uint16_t)rs3 << 8) | rs2)
            + (float)rs1 * (1.0f / 256.0f)) * (1.0f / 65536.0f);
}
