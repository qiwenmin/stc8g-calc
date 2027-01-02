/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * BCD 超越函数（设计 06 §7）。全部在 13 位工作寄存器 t[] 上运算，结果回到
 * t[R0] 后经 wto_bcd 舍入到 9 位；出错时目标不变。
 * 与设计稿的差异（精度/Flash 更优，行为一致）：
 *   - atan 用正切和角公式（只需除法）代替半角公式（需 sqrt）做规约；
 *   - sqrt 初值表按 [√d, √(d+1)] 等相对误差取值（≤ 17%），迭代 4 次；
 *   - 级数项数按 9 位精度裁剪（ln 9 项、exp 9 项、sin/cos 6 项、atan 5 项），
 *     实测全部 ≤ 1 ulp(9)；
 *   - RND 每位十进制数字各取一次 xorshift32 高字节（拒绝采样），代替 48 位取模。 */

#include "compat.h"
#include <stdbool.h>
#include <stdint.h>
#include "bcd.h"
#include "bcd_consts.h"
#include "calc_math.h"

static angle_mode cur_angle = ANG_DEG;

#define CMP_R0_RC()  wcmp((R0 << 3) | RC)
#define CMP_R1_RC()  wcmp((R1 << 3) | RC)
#define CMP_R2_RC()  wcmp((R2 << 3) | RC)

/* 当前角度单位的周期 / 直角常数对 (hi, lo) 的首下标 */
static uint8_t ph_of(void) { return (uint8_t)(K_PER_DEG + 2 * (uint8_t)cur_angle); }
static uint8_t qh_of(void) { return (uint8_t)(K_QUA_DEG + 2 * (uint8_t)cur_angle); }

/* ================================================================
 * 内部核：均在 t[R0] 上原地计算（另注者除外）
 * ================================================================ */

/* t[R0] = √t[R0]（t[R0] > 0）。x = m×10^E，E 为奇数时改算 √(x/10)（指数成偶数），
   末尾乘 √10。初值 y₀ = 表[m 首位]×10^(E/2)，表中常数是区间 [√d, √(d+1)] 内使
   最大相对误差最小的 4 位整数（≤ 17%）：牛顿 4 次 → 1.5% → 1.1e-4 → 6e-9 → 2e-17。 */
static const __code int16_t sqrt_tab[10] = {
    0, 1172, 1557, 1856, 2111, 2338, 2544, 2733, 2911, 3079
};

static void do_sqrt(void) {
    int8_t e = wgete(R0);
    uint8_t d = t[R0].b[0], odd = (uint8_t)(e & 1), i;

    if (odd) { e--; wexp(R0, e); }
    wseti(sqrt_tab[d]);
    WMOV(R1, RC);
    wexpadd(R1, (int8_t)((e >> 1) - 3));   /* e 为偶数，算术右移即除 2 */
    for (i = 0; i < 4; i++) {              /* y ← (y + x/y)/2 */
        WMOV(R2, R0);
        WDIV(R2, R1);
        WADD(R2, R1);
        whalve(R2);
        WMOV(R1, R2);
    }
    WMOV(R0, R1);
    if (odd) { wldc(K_SQRT10); WMUL(R0, RC); }
}

/* t[R0] = ln(t[R0])（t[R0] > 0）。x = m×10^E，m 反复除 2 到 [1, 2)（j 次），
   z = (m−1)/(m+1)，ln(m) = z·Horner(KLN)，ln(x) = E·ln10 + j·ln2 + ln(m)。
   占用 R0、R1、R3，R2 保持不变（pow_core 用它保存指数）。 */
static void do_ln(void) {
    static int8_t E;
    static uint8_t j;
    E = wgete(R0);
    j = 0;

    wexp(R0, 0);
    while (j < 3) {
        wldc(K_TWO);
        if (CMP_R0_RC() < 0) break;
        WDIV(R0, RC);
        j++;
    }
    wldc(K_ONE);
    WMOV(R1, RC);
    WSUB(R0, R1);                          /* m − 1 */
    WMOV(R1, R0);
    wldc(K_TWO);
    WADD(R1, RC);                          /* (m − 1) + 2 = m + 1 */
    WDIV(R0, R1);                          /* z */
    WMOV(R1, R0);
    WMUL(R1, R1);                          /* z² */
    WMOV(R3, R1);                          /* Horner 乘子 */
    WMOV(R1, R0);                          /* 保存 z（R2 留给调用方） */
    whorner(KLN8, 9);                      /* 至 z^17，余项 2z^19/19 ≤ 1.1e-10 */
    WMUL(R0, R1);
    while (j--) { wldc(K_LN2); WADD(R0, RC); }
    wseti(E);
    WMOV(R1, RC);
    wldc(K_LN10);
    WMUL(R1, RC);
    WADD(R0, R1);
}

/* t[R0] = e^(t[R0])。范围检查后 k = round(x/ln2)，
   r = x − k·ln2_hi − k·ln2_lo（Cody-Waite：hi 11 位，|k| ≤ 333 时乘积至多 14 位，13 位下末位
   截断对 r 的影响 ≤ 5e-12，远小于级数余项），
   e^r = Horner(KEXP8, 9)（|r| ≤ ln2/2 时余项 r^9/9! ≤ 1.6e-10），再乘 2^|k|。 */
static void do_exp(void) {
    static int16_t k;
    static uint16_t n;

    wldc(K_EXP_MAX);
    if (CMP_R0_RC() > 0) { bcd_last_err = M_OVERFLOW; return; }
    wldc(K_EXP_MIN);
    if (CMP_R0_RC() < 0) { wzero(R0); return; }
    WMOV(R1, R0);                          /* x */
    wldc(K_LN2);
    WDIV(R0, RC);                          /* x/ln2 */
    k = wtoi_round(R0);
    wseti(k);
    WMOV(R2, RC);                          /* k */
    wldc(K_LN2_HI);
    WMOV(R3, RC);
    WMUL(R3, R2);
    WSUB(R1, R3);                          /* x − k·ln2_hi */
    wldc(K_LN2_LO);
    WMUL(RC, R2);
    WSUB(R1, RC);                          /* r ∈ [−ln2/2, ln2/2] */
    WMOV(R3, R1);
    whorner(KEXP8, 9);                      /* e^r：至 r^8，余项 r^9/9! ≤ 1.6e-10 */
    WMOV(R1, R0);
    wseti(2);
    WMOV(R2, RC);
    wseti(1);
    WMOV(R0, RC);
    n = (k < 0) ? (uint16_t)-k : (uint16_t)k;
    while (n) {
        if (n & 1) WMUL(R0, R2);
        n >>= 1;
        if (n) WMUL(R2, R2);
    }
    if (k < 0) { WDIV(R1, R0); WMOV(R0, R1); } else WMUL(R0, R1);
}

/* 一轮规约：t[R0] −= q·(K[idx] + K[idx+1])·10^scale，q = floor(t[R1]/K[idx])
   截断为整数，留在 t[R2]。调用方把 t[R1] 设为取商用的被除数。 */
static void reduce_round(uint8_t idx, int8_t scale) {
    wldc(idx);
    WDIV(R1, RC);
    wtrunc(R1);
    WMOV(R2, R1);                          /* q */
    WMUL(R1, RC);                          /* q·hi */
    wldc((uint8_t)(idx + 1));
    WMUL(RC, R2);                          /* q·lo */
    if (scale) { wexpadd(R1, scale); wexpadd(RC, scale); }
    WSUB(R0, R1);
    WSUB(R0, RC);
}

/* sincos_core：r = t[R2]（弧度，|r| ≤ π/4）→ t[R1] = sin r，t[R0] = cos r */
static void sincos_core(void) {
    WMOV(R3, R2);
    WMUL(R3, R3);                          /* r² */
    whorner(KSIN5, 6);                     /* 至 r^11，余项 r^13/13! ≤ 7e-12 */
    WMUL(R0, R2);
    WMOV(R1, R0);                          /* sin r */
    whorner(KCOS5, 6);                     /* 至 r^10，余项 r^12/12! ≤ 1.2e-10 */
}

/* 三角公共部分：which 0 = sin、1 = cos、2 = tan。
   1. 分段规约：E ≥ n（RAD 7 位、DEG/GRAD 12 位）时每轮取前 n 位作整数 D，
      减去 floor(D/period)·period·10^t（t = E−n+1 ≥ 1，故是周期的整数倍），
      量级每轮下降 6～9 位，轮数有界；
   2. 单轮 x mod period（Cody-Waite hi/lo：q·hi 不超过 13 位、精确）；
      余数为负的微小值时取绝对值并翻转 sin 的符号，不做加回周期的舍入；
   3. 象限折叠：q = floor(x/直角)，r = x − q·直角（hi 为下近似，r ∈ (−tiny, 直角)；
      r < 0 时取 |r|、q−− 并视为上半区）；再按八分区折到 [0, π/4]：
      2r > 直角 时 θ = 直角 − r（h = 1），否则 θ = r；转弧度；
   4. sincos_core(θ) → (s, c)。记 swap = (q&1)^h：swap 时 (sin,cos) = (c,s)，
      否则 (s,c)；sin 的符号由 q≥2 决定，cos 的符号由 (q&1)^(q>>1) 决定；
   5. TAN 的 |cos| < 1e-14 报 M_DIV0。结果舍入回 *x。 */
/* 跨调用存活的局部量用静态变量：SDCC --stack-auto 下活跃寄存器在每次调用前后
   都要 push/pop（每次调用 8～12 B），静态量直接寻址更省。单线程、不可重入。 */
static __xdata bcd_t *gx;      /* trig 的目标 */
static uint8_t t_which, t_neg, t_h, t_q;

static void trig_common(__xdata bcd_t *x, uint8_t which) {
    int8_t n;
    uint8_t i;

    gx = x;
    t_which = which;
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    t_neg = wis_neg(R0);
    if (t_neg) wneg(R0);
    n = (cur_angle == ANG_RAD) ? 7 : 12;
    while (wgete(R0) >= n) {              /* t = E − n + 1 ≥ 1：减数才是周期的整数倍 */
        WMOV(R1, R0);
        for (i = n; i < WDIG; i++) t[R1].b[i] = 0;
        wexp(R1, (int8_t)(n - 1));         /* lead：前 n 位作整数 D，x = D·10^t + rest */
        reduce_round(ph_of(), (int8_t)(wgete(R0) - (n - 1)));   /* x −= floor(D/period)·period·10^t */
        if (wis_neg(R0)) wneg(R0);
    }
    WMOV(R1, R0);
    reduce_round(ph_of(), 0);              /* hi 是周期的下近似：q 只会偏大不会偏小 */
    if (wis_neg(R0)) { wneg(R0); t_neg ^= 1; }   /* 余数为 −tiny：≡ period − tiny，sin 变号 */
    WMOV(R1, R0);
    reduce_round(qh_of(), 0);
    t_q = (uint8_t)wtoi_round(R2);
    if (wis_neg(R0)) {
        /* r = −tiny：(q−1)·直角 + (直角 − tiny)，落在八分区的上半区 */
        wneg(R0);
        t_q--;
        t_h = 1;
    } else {
        WMOV(R1, R0);                      /* 八分区：2r > 直角 → θ = 直角 − r */
        WADD(R1, R1);
        wldc(qh_of());
        t_h = 0;
        if (CMP_R1_RC() > 0) {
            WMOV(R1, RC);                  /* 直角高段 */
            WSUB(R1, R0);
            wldc((uint8_t)(qh_of() + 1));
            WADD(R1, RC);
            WMOV(R0, R1);
            t_h = 1;
        }
    }
    wldc((uint8_t)(K_TORAD_DEG + (uint8_t)cur_angle));
    WMUL(R0, RC);                          /* 转弧度 */
    WMOV(R2, R0);
    sincos_core();
    if ((t_q & 1) ^ t_h) { WMOV(R2, R0); WMOV(R0, R1); WMOV(R1, R2); }
    if (t_q & 2) wneg(R1);                     /* sin 变号 */
    if ((t_q & 1) ^ (t_q >> 1)) wneg(R0);       /* cos 变号 */
    if (t_which == 1) { wto_bcd(gx); return; }  /* cos：结果已在 R0 */
    if (t_neg) wneg(R1);
    if (t_which == 0) { WMOV(R0, R1); wto_bcd(gx); return; }
    wldc(K_1EM14);
    if (wcmp_abs((R0 << 3) | RC) < 0) { bcd_last_err = M_DIV0; return; }
    WMOV(R2, R1);
    WDIV(R2, R0);
    WMOV(R0, R2);
    wto_bcd(gx);
}

/* t[R0] = atan(t[R0])（弧度）。|x| > 1：atan(x) = π/2 − atan(1/x)。再用正切和角公式
   把 |x| 压到 ≤ tan(π/32)：x > t_i 时 x ← (x − t_i)/(1 + x·t_i)，累加 θ_i
   （θ_i = π/8, π/16, π/32）；最后 x·(1 − x²/3 + … + x⁸/9)（5 项，余项 ≤ 8e-12）。 */
static void do_atan(void) {
    static uint8_t neg, inv;
    uint8_t i;

    neg = wis_neg(R0);
    inv = 0;
    if (wis_zero(R0)) return;
    if (neg) wneg(R0);
    wldc(K_ONE);
    if (CMP_R0_RC() > 0) {
        WMOV(R2, R0);
        WDIV(RC, R2);
        WMOV(R0, RC);
        inv = 1;
    }
    wzero(R2);                              /* 累加角 */
    for (i = 0; i < 3; i++) {
        wldc((uint8_t)(K_ATAN0_T + 2 * i));
        if (CMP_R0_RC() > 0) {
            WMOV(R1, RC);                   /* t */
            WMOV(R3, R0);                   /* x */
            WSUB(R0, RC);                   /* x − t */
            WMUL(R3, R1);
            wldc(K_ONE);
            WADD(R3, RC);                   /* x·t + 1 */
            WDIV(R0, R3);
            wldc((uint8_t)(K_ATAN0_A + 2 * i));
            WADD(R2, RC);
        }
    }
    WMOV(R1, R0);                           /* x */
    WMOV(R3, R0);
    WMUL(R3, R3);                           /* x² */
    whorner(KATAN4, 5);
    WMUL(R0, R1);
    WADD(R0, R2);
    if (inv) {
        wneg(R0);
        wldc(K_QUA_RAD);
        WMOV(R1, RC);
        wldc(K_QUA_RAD_LO);
        WADD(R1, RC);
        WADD(R0, R1);                       /* π/2 − atan(1/x) */
    }
    if (neg) wneg(R0);
}

/* 弧度 → 当前角度单位（RAD 不乘） */
static void to_angle(void) {
    if (cur_angle == ANG_RAD) return;
    wldc((uint8_t)(K_RAD2ANG_DEG + (uint8_t)cur_angle));
    WMUL(R0, RC);
}

/* 幂：t[R0] = |y|，指数 t[R1]（可为负）。整数指数且 |x| < 10^6 走二进制幂；
   非整数或更大的整数指数走 exp(x·ln|y|)。二进制幂每次平方都把已有的舍入误差
   放大一倍，13 位工作精度下指数 ≥ 10^6（20 次平方）时误差可达 5 ulp(9)，
   而 exp 路径的相对误差 ~|x·ln y|·5e-14，9 位内 ≤ 1 ulp，故以 10^6 为界。
   结果 t[R0] = |y|^x。 */
static void pow_core(void) {
    static uint32_t n;
    int8_t e;
    uint8_t i;
    n = 0;

    if (!wis_int(R1) || wgete(R1) >= 6) {
        WMOV(R2, R1);                       /* do_ln/do_exp 占用 R1，指数存 R2 */
        do_ln();
        WMUL(R0, R2);
        do_exp();
        return;
    }
    e = wgete(R1);
    for (i = 0; i <= (uint8_t)e; i++) n = (n << 3) + (n << 1) + t[R1].b[i];   /* 10n = 8n + 2n */
    wseti(1);
    WMOV(R2, RC);
    while (n) {
        if (n & 1) WMUL(R2, R0);
        n >>= 1;
        if (n) WMUL(R0, R0);
    }
    if (wis_neg(R1)) {
        wseti(1);
        WDIV(RC, R2);                       /* 1/|y|^|x| */
        WMOV(R2, RC);
    }
    WMOV(R0, R2);
}

/* ================================================================
 * 公开函数
 * ================================================================ */

static const __code bcd_t bcd_one_c = { BCD_BIAS, { 0x10, 0, 0, 0, 0 }, 0, 0 };

static void bcd_from_code(__xdata bcd_t *r, const __code bcd_t *s) {
    uint8_t i;
    for (i = 0; i < sizeof(bcd_t); i++) ((__xdata uint8_t *)r)[i] = ((const __code uint8_t *)s)[i];
}

void bcd_one(__xdata bcd_t *r) { bcd_from_code(r, &bcd_one_c); }

/* x = 1/x（x = 0 → M_DIV0）、x = x²：Forth 的 1/X 与 x² 键 */
void bcd_inv(__xdata bcd_t *x) {
    static __xdata bcd_t one;
    bcd_last_err = M_OK;
    if (bcd_is_zero(x)) { bcd_last_err = M_DIV0; return; }
    bcd_one(&one);
    bcd_div(&one, x);
    bcd_copy(x, &one);
}

void bcd_sq(__xdata bcd_t *x) { bcd_mul(x, x); }

void math_set_angle(angle_mode m) { cur_angle = m; }
angle_mode math_get_angle(void) { return cur_angle; }

/* 四则公共序列：t[R1] = b，t[R0] = a，t[R0] = a OP b，舍入回 a */
static void binop(__xdata bcd_t *a, __xdata bcd_t *b, uint8_t op) {
    bcd_last_err = M_OK;
    wfrom_bcd(b);
    WMOV(R1, R0);
    wfrom_bcd(a);
    wop(op);
    wto_bcd(a);
}

void bcd_add(__xdata bcd_t *a, __xdata bcd_t *b) { binop(a, b, OP_ADD | (R0 << 3) | R1); }
void bcd_sub(__xdata bcd_t *a, __xdata bcd_t *b) { binop(a, b, OP_SUB | (R0 << 3) | R1); }
void bcd_mul(__xdata bcd_t *a, __xdata bcd_t *b) { binop(a, b, OP_MUL | (R0 << 3) | R1); }
void bcd_div(__xdata bcd_t *a, __xdata bcd_t *b) { binop(a, b, OP_DIV | (R0 << 3) | R1); }

void bcd_sqrt(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    if (wis_neg(R0)) { bcd_last_err = M_DOMAIN; return; }
    if (!wis_zero(R0)) do_sqrt();
    wto_bcd(x);
}

void bcd_sin(__xdata bcd_t *x) { trig_common(x, 0); }
void bcd_cos(__xdata bcd_t *x) { trig_common(x, 1); }
void bcd_tan(__xdata bcd_t *x) { trig_common(x, 2); }

void bcd_asin(__xdata bcd_t *x) {
    static uint8_t neg;
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    neg = wis_neg(R0);
    if (neg) wneg(R0);
    wldc(K_ONE);
    if (CMP_R0_RC() > 0) { bcd_last_err = M_DOMAIN; return; }
    if (CMP_R0_RC() == 0) {
        wldc(K_QUA_RAD);                   /* ±π/2 */
        WMOV(R0, RC);
        wldc(K_QUA_RAD_LO);
        WADD(R0, RC);
    } else {
        WMOV(R3, R0);                       /* |x|（do_sqrt 占用 R1/R2） */
        wldc(K_ONE);
        WMOV(R1, RC);
        WSUB(R1, R0);                       /* 1 − |x| */
        wldc(K_ONE);
        WADD(RC, R3);                       /* 1 + |x| */
        WMUL(R1, RC);                       /* (1 − |x|)(1 + |x|)，|x|→1 时无抵消 */
        WMOV(R0, R1);
        do_sqrt();
        WDIV(R3, R0);                       /* tan(θ) = |x|/√(1 − x²) */
        WMOV(R0, R3);
        do_atan();
    }
    if (neg) wneg(R0);
    to_angle();
    wto_bcd(x);
}

void bcd_atan(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    do_atan();
    to_angle();
    wto_bcd(x);
}

void bcd_ln(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    if (wis_zero(R0) || wis_neg(R0)) { bcd_last_err = M_DOMAIN; return; }
    do_ln();
    wto_bcd(x);
}

/* log10(x) = ln(x)/ln 10：商在 13 位工作精度下完成（若先把 ln 舍入到 9 位再除，
   log x ≈ 85 时误差达 10 ulp）。x = 10^k 时 E·ln10 ÷ ln10 精确得 k。 */
void bcd_log10(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    if (wis_zero(R0) || wis_neg(R0)) { bcd_last_err = M_DOMAIN; return; }
    do_ln();
    wldc(K_LN10);
    WDIV(R0, RC);
    wto_bcd(x);
}

void bcd_exp(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    do_exp();
    wto_bcd(x);
}

/* 10^x = exp(x·ln 10)：指数在 13 位精度下合成后交给 exp 核。 */
void bcd_exp10(__xdata bcd_t *x) {
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    wldc(K_LN10);
    WMUL(R0, RC);
    do_exp();
    wto_bcd(x);
}

/* 幂/根公共部分：t[R1] = 指数，R0 ← |y|，pow_core 后按 neg 决定符号，舍入回 y */
static void pow_finish(__xdata bcd_t *y, uint8_t neg) {
    pow_core();
    if (bcd_last_err != M_OK) return;
    if (neg) wneg(R0);
    wto_bcd(y);
}

void bcd_pow(__xdata bcd_t *y, __xdata bcd_t *x) {
    uint8_t negy, odd = 0;
    bcd_last_err = M_OK;
    if (bcd_is_zero(x)) { bcd_one(y); return; }             /* x^0 = 1，含 0^0 */
    if (bcd_is_zero(y)) {                                   /* 0^x */
        if (bcd_is_neg(x)) bcd_last_err = M_DIV0; else bcd_zero(y);
        return;
    }
    wfrom_bcd(x);
    WMOV(R1, R0);
    wfrom_bcd(y);
    negy = wis_neg(R0);
    if (negy) {
        if (!wis_int(R1)) { bcd_last_err = M_DOMAIN; return; }
        { int8_t e = wgete(R1); if (e >= 0 && e < WDIG) odd = t[R1].b[e] & 1; }
        wneg(R0);
    }
    pow_finish(y, negy && odd);
}

/* y = y^(1/x)。调用方已检查：x ≠ 0，y < 0 时 x 为奇整数（结果取负）。 */
void bcd_root(__xdata bcd_t *y, __xdata bcd_t *x) {
    uint8_t negy;
    bcd_last_err = M_OK;
    if (bcd_is_zero(y)) {                                   /* 0 的负次根 → E-D0 */
        if (bcd_is_neg(x)) bcd_last_err = M_DIV0; else bcd_zero(y);
        return;
    }
    wfrom_bcd(x);
    wseti(1);
    WDIV(RC, R0);                           /* 1/x：13 位，不经 9 位舍入 */
    WMOV(R1, RC);
    wfrom_bcd(y);
    negy = wis_neg(R0);
    if (negy) wneg(R0);
    pow_finish(y, negy);
}

/* x!：非负整数，≤ 69（69! ≈ 1.7×10^98；70! 溢出）。循环乘 2..n。 */
void bcd_factorial(__xdata bcd_t *x) {
    int8_t e;
    uint8_t n, i;
    bcd_last_err = M_OK;
    wfrom_bcd(x);
    if (wis_neg(R0) || !wis_int(R0)) { bcd_last_err = M_DOMAIN; return; }
    e = wgete(R0);
    if (e >= 2) { bcd_last_err = M_OVERFLOW; return; }
    n = (e < 0) ? 0 : t[R0].b[0];
    if (e == 1) n = (uint8_t)(((n << 3) + (n << 1)) + t[R0].b[1]);
    if (n > 69) { bcd_last_err = M_OVERFLOW; return; }
    wseti(1);
    WMOV(R0, RC);
    for (i = 2; i <= n; i++) { wseti((int16_t)i); WMUL(R0, RC); }
    wto_bcd(x);
}

/* ---------------- bcd_t 级小函数 ---------------- */

/* 数字 i（0..11）的 nibble 掩码与字节 */
static void clear_digits_from(__xdata bcd_t *x, uint8_t i) {
    for (; i < PDIG; i++) {
        __xdata uint8_t *p = &x->m[i >> 1];
        *p = (i & 1) ? (uint8_t)(*p & 0xF0) : (uint8_t)(*p & 0x0F);
    }
}

void bcd_int(__xdata bcd_t *x) {
    int8_t e = (int8_t)((int16_t)x->e - BCD_BIAS);
    if (e >= 11) return;
    if (e < 0) { bcd_zero(x); return; }
    clear_digits_from(x, (uint8_t)(e + 1));
}

void bcd_frac(__xdata bcd_t *x) {
    __xdata static bcd_t tmp;
    bcd_copy(&tmp, x);
    bcd_int(&tmp);
    bcd_sub(x, &tmp);
}

void bcd_abs(__xdata bcd_t *x) { x->s = 0; }

bool bcd_is_int(const __xdata bcd_t *x) {
    uint8_t i;
    int8_t e = (int8_t)((int16_t)x->e - BCD_BIAS);
    if (e >= 11) return true;
    if (e < 0) return bcd_is_zero(x);
    for (i = (uint8_t)(e + 1); i < PDIG; i++) if (BCD_DIG(x, i)) return false;
    return true;
}

bool bcd_is_odd_int(const __xdata bcd_t *x) {
    int8_t e = (int8_t)((int16_t)x->e - BCD_BIAS);
    if (e < 0 || e > PDIG - 1 || !bcd_is_int(x)) return false;   /* e ≥ 9 时末位为 0，必为偶数 */
    return (BCD_DIG(x, (uint8_t)e) & 1) != 0;
}

void bcd_const(__xdata bcd_t *r, uint8_t idx) { bcd_from_code(r, &bcd_pub[idx]); }

void bcd_halfpi(__xdata bcd_t *r) {
    bcd_last_err = M_OK;
    wldc((uint8_t)(K_QUA_DEG + 2 * (uint8_t)cur_angle));
    WMOV(R0, RC);
    if (cur_angle == ANG_RAD) { wldc(K_QUA_RAD_LO); WADD(R0, RC); }
    wto_bcd(r);
}

math_err math_err_last(void) { return bcd_last_err; }
void math_clear_err(void) { bcd_last_err = M_OK; }

/* ---------------- 随机数：xorshift32（设计 04） ---------------- */
/* 状态按 4 个 uint8_t 存放（rs0 最低字节），三条移位全部手写成字节运算：
   SDCC 的 16/32 位移位序列在组合表达式里依赖残留进位（实测目标机上算错，
   主机 gcc 却正确），字节运算则逐条可核。种子 0 是吸收态，兜底为固定非零常数。 */
static uint8_t rs0, rs1, rs2, rs3;

void math_random_seed(uint32_t seed) {
    uint32_t v = seed ? seed : 0x9E3779B9u;
    rs0 = (uint8_t)v;
    rs1 = (uint8_t)(v >> 8);
    rs2 = (uint8_t)(v >> 16);
    rs3 = (uint8_t)(v >> 24);
}

/* x ^= x << 13：新字节 1 取旧字节 0 的低 3 位，新字节 2 取旧字节 0 的高 5 位与
   旧字节 1 的低 3 位，依次类推（见设计 04 §3） */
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

static void xs_next(void) {
    xs_shl13();
    xs_shr17();
    xs_shl5();
}

/* 9 位十进制 [0, 1)：每位数字各取一次状态的高字节，≥ 250 时重抽（拒绝采样，
   期望 1.02 次/位），对 10 取模。 */
static uint8_t rnd_digit(void) {           /* xorshift32 高字节，拒绝采样后对 10 取模 */
    uint8_t v;
    do { xs_next(); v = rs3; } while (v >= 250);
    return (uint8_t)((unsigned char)v % (unsigned char)10);
}

/* 开机后第一次按键时由 main.c 调用：把按键时刻（io_millis）混入状态并推进两步。
   上电路径是周期确定的，forth_init 里用 io_millis 做的种子每次开机都相同（模拟器
   实测 104 ms），开机后的序列会一模一样；而第一次按键的时刻带有人手抖动（几十毫秒），
   异或进状态后序列就各不相同。SEED 一定发生在某个按键之后，可复现性不受影响。 */
void math_random_mix(uint16_t v) {
    rs0 ^= (uint8_t)v;
    rs1 ^= (uint8_t)(v >> 8);
    xs_next();
    xs_next();
    if (!(rs0 | rs1 | rs2 | rs3)) math_random_seed(0x9E3779B9u);
}

void math_random(__xdata bcd_t *r) {
    __xdata uint8_t *m = r->m;
    uint8_t i, v;
    for (i = 0; i < PM - 1; i++) {
        v = (uint8_t)(rnd_digit() << 4);
        *m++ = (uint8_t)(v | rnd_digit());
    }
    *m = (uint8_t)(rnd_digit() << 4);       /* 第 9 位在高 nibble，低 nibble 恒 0 */
    r->s = 0;
    r->e = bcd_is_zero(r) ? BCD_BIAS : (uint8_t)(BCD_BIAS - 1);   /* 0.dddddddddddd = d.ddddddddddd×10^-1 */
}

void math_random_seed_bcd(const __xdata bcd_t *x) {
    uint8_t i;
    const __xdata uint8_t *p = (const __xdata uint8_t *)x;
    math_random_seed(0x9E3779B9u);
    for (i = 0; i < sizeof(bcd_t); i++) {   /* 滚动哈希：状态异或字节后推进一次 */
        rs3 ^= p[i];
        xs_next();
    }
    if (!(rs0 | rs1 | rs2 | rs3)) math_random_seed(0x9E3779B9u);
}
