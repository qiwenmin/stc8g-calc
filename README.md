# STC8G RPN 计算器

[![License: GPL-3.0-only](https://img.shields.io/badge/License-GPL--3.0--only-blue.svg)](LICENSE)
[![PlatformIO](https://img.shields.io/badge/PlatformIO-intel__mcs51-orange.svg)](platformio.ini)
[![MCU](https://img.shields.io/badge/MCU-STC8G1K17-green.svg)](boards/stc8g1k17.json)

基于 STC8G1K17（增强型 8051，17 KB Flash、1 KB XRAM、11.0592 MHz
内部振荡器）的 RPN 科学计算器固件：TM1638 驱动 8 位数码管 +
19 键矩阵键盘，另有一个电源键（S4）。三页键盘共 52 个功能，
数值为 **9 位有效数字的 BCD 浮点**（范围 ±10⁻⁹⁹ ～ ±10⁹⁹），
全部固件约 16.1 KB，C 语言实现，无操作系统。

```text
3 Enter 5 +        → 8
12 Enter 3 + 7 ×   → 105        （即 (12 + 3) × 7）
30 Fn 7            → 0.5        （sin 30°，DEG 模式）
```

## 特性

- **RPN 四栈 X/Y/Z/T**：无 `=`、无括号，`Enter` 分隔输入，中间结果随时可见；
  `Enter` 在无输入时复制 X（`Enter ×` 即平方）。
- **三页键盘**：主页面（数字/四则/EE 指数输入）、Fn 页 1
  （三角与反三角、π、e、幂、根、对数、指数、DRG 角度切换）、
  Fn 页 2（STO/RCL、栈操作、随机数 SEED/RND/RNDI、INT/FRAC/ABS/阶乘）。Fn 为一次性前缀键，
  下一键执行后自动回到主页面。
- **工程计数法显示**：符号位 + 4 位有效数字 + 指数符号 + 两位指数
  （指数为 3 的倍数），如 `123456` 显示 ` 123.5 03`；
  长按 Fn 显示 7 位全精度。
- **DEG / RAD / GRAD** 角度模式切换；`EE` 指数输入（`1.3 EE 12` = 1.3×10¹²）。
- **错误不污染栈**：除零 `E-D0`、域错误 `E-B0`、溢出 `E-0F`，
  出错时栈保持原状并蜂鸣一次，下一键恢复。
- **电源自锁**：MCU 经 P3.7 锁存电源，空闲 60 s 自动关机，
  S4 长按关机、短按开机；无源蜂鸣器由固件以约 4 kHz 方波驱动。
- **9 位 BCD 浮点**：十进制尾数 + 十进制指数（设计 06），输入即尾数、
  显示即尾数，`EE 99` 不再有换算误差；内部 13 位工作精度
  （4 位保护位），四则运算正确舍入（ties 远离零），超越函数 ≤ 5 ulp
  （实测最差 0.62 ulp）。
- **手写数学核**：SDCC 无默认 libm、随附 8051 数学库又过大，
  故全部运算用 BCD 原语手写（`src/bcd.c` 基础算术、`src/calc_math.c`
  超越函数），`acos` 仍由 Forth 词条组合；不链接任何 `float` 库。

## 硬件

| 项目 | 内容 |
|---|---|
| MCU | STC8G1K17（SOP-16），内部振荡器 11.0592 MHz |
| 显示 | TM1638 + 两只 4 位 7 段数码管，共 8 位 |
| 键盘 | 19 个矩阵键（K1–K3 × SEG1–SEG8）+ S4 电源/退格键 |
| 供电 | 3 V，Q2/Q3 电源自锁，无物理电源开关 |
| 蜂鸣器 | LS1 无源蜂鸣器，经 Q1 驱动 |

电路图与逐项核对见 [`docs/HARDWARE.md`](docs/HARDWARE.md)
与 [`docs/schematic.jpg`](docs/schematic.jpg)。使用者手册见
[`docs/manual.html`](docs/manual.html)，键帽打印文件见
[`docs/keycaps.pdf`](docs/keycaps.pdf)。

## 键盘布局

Fn 是**一次性前缀键**：按 Fn 切到 Fn 页 1，再按切到 Fn 页 2；
下一键执行后自动回到主页面。Fn 页横幅 `F1`/`F2` 持续显示。

### 主页面（Page 0）

| Fn   | EE   | +/-  | DEL  |
|------|------|------|------|
| 7    | 8    | 9    | ÷    |
| 4    | 5    | 6    | ×    |
| 1    | 2    | 3    | −    |
| 0    | .    | Enter| +    |

- `DEL`（S4）短按退格；长按 ≥ 0.8 s 关机（显示 `0FF`）。关机状态下按 S4 开机。
- 空闲 60 s 自动关机。
- `Fn` 长按：全精度预览（7 位有效数字，隐藏指数），松开恢复。
- `EE`：指数输入模式（如 `1.3 EE 12` = 1.3×10¹²）。

### Fn 页 1（数学函数）

| Fn   | π    | e    | C    |
|------|------|------|------|
| SIN  | COS  | TAN  | DRG  |
| ASIN | ACOS | ATAN | 1/X  |
| x²   | EXP  | 10ˣ  | yˣ   |
| SQRT | LN   | LOG  | ˣ√y  |

- `C`（S4 短按）：清除整个输入，栈不变。
- `DRG`：循环 `DEG → RAD → GRAD`，默认 DEG。
- `yˣ`（Y 的 X 次方，代码里叫 `x^y`）：`2 Enter 3 Fn −` = 8。`ˣ√y`（X 次根号 Y，代码里叫 `root`）：`27 Enter 3 Fn +` = 3。
  字母即栈寄存器（HP 写法）：先输入的是 Y，后输入的是 X。

### Fn 页 2（栈与存储器）

| Fn   | STO  | RCL  | X↔Y |
|------|------|------|-----|
| CLX  | CLST | DROP | ROLL |
| SEED | RND  | RNDI | —   |
| INT  | FRAC | ABS  | x!  |
| —    | —    | —    | —   |

按主题分行：存储器与交换、栈的清除/移除、随机数、数的加工；第 5 行预留。
按键 `Fn Fn EE`（`STO`）、`Fn Fn ±`（`RCL`）、`Fn Fn ON/←`（`X↔Y`，短按）；
`ROLL` 在 `Fn Fn ÷`，`INT`/`FRAC`/`ABS`/`x!` 在 `Fn Fn 1`/`2`/`3`/`−`。S4 长按始终关机。
预留位按下蜂鸣。
`STO` 把 X 存入单个易失存储器 M（输入中先入栈，栈不动）；`RCL` 把 M 压入栈
（HP 语义：X→Y→Z→T，M→X；输入中先结束输入）。没有 MC，清 M 用 `0 Fn Fn EE`。
M 上电清零、断电丢失。
随机数：`Fn Fn 4`（`SEED`）以 X 设生成器种子（任意数）并消耗 X，之后序列可复现（不设种子时，开机后第一次按键的
时刻混入状态，每次开机的序列通常不同）；
`Fn Fn 5`（`RND`）把 `[0, 1)` 的均匀数压入栈；`Fn Fn 6`（`RNDI`，线程码）生成
`[Y, X]` 内的均匀整数（含两端，如 `1 Enter 6 Fn Fn 6`）。

## 显示与数值

工程计数法：符号位 + 4 位有效数字（小数点位置随量级）+ 指数符号 + 两位指数。
例：`123456` 显示 ` 123.5 03`，`-0.0012345` 显示 `-1.234-03`。

错误码：`E-D0`（除零类）、`E-B0`（域错误）、`E-0F`（溢出）。
错误时栈不变，蜂鸣一次，下一键恢复。

数值使用十进制 BCD 浮点：9 位有效数字（输入第 10 位起被忽略，不设舍入位）、
十进制指数 ±99（`EE` 两位）。`1 EE 99` 合法，9.99999999×10⁹⁹ 为最大值；
超出（如 `999999999 EE 99`）显示 `E-0F` 并保留原栈；
小于 10⁻⁹⁹ 的非零值下溢为 `0`（不报错）。四则运算舍入到 9 位、
ties 远离零；超越函数在保证区间内相对误差 ≤ 5×10⁻⁹
（实测最差 0.62 ulp，即 9 位内基本正确舍入），见 `docs/design/06-bcd-math-refactor.md`；
设计上的取舍与维护须知见 `docs/design/07-bcd-rationale.md`。

## 实现架构：最小 Forth + threaded code

固件由一个最小 Forth 解释器驱动（`src/forth.c`）：

- **内循环 NEXT**：从 code 空间的代码域（CFA 函数指针数组）逐个取 CFA 并调用原语；
  词条是 CFA 数组（threaded code），以 `NULL` CFA 结束。无名字表、无文本解释。
- **原语**（29 个）：输入编辑、栈操作、`COMMIT/SAVE/CHECK`（一元函数统一骨架）、
  四则、`x^y`/`root`、DRG、常数等。全部按键动作共用 9 个 colon 词条
  （`w_unary`/`w_sin`/`w_acos`/`w_log`/`w_pow10`/`w_binop`/`w_digit`/`w_lit`/`w_powroot`）
  + 16 个单原语词条，参数经 `forth_press` 从 `key_bytes[页][键]` 表取出后由 `param` 寄存器传入。
- **主循环**（`src/main.c`）只负责按键扫描、Fn/S4 长按（切页/全精度预览/关机）
  与空闲关机，其余动作全部是字典词条。
- BCD 基础算术 `src/bcd.c`：9 位公开格式 `bcd_t` 与 13 位工作格式 `wbcd_t`，
  工作寄存器 `t[R0..R3]` + 常数寄存器 `RC`，二元运算用单字节编码
  `wop(code)` 分派（调用点仅 4 B），常数只经 `wldc(idx)` 装入 `RC`。
  为省 Flash 全部用 8 位循环/指针与内联 `MUL AB`/`DIV AB`，
  指数用 int8 饱和运算。
- 数学核 `src/calc_math.c`：`exp`/`ln`/`sqrt`/`sincos`/`atan`/`pow`/`x!`
  核心，`log10`/`10^x`/`sin` 等衍生函数在 13 位工作精度下合成
  （`log10 = ln/ln10`、`10^x = exp(x·ln10)`），`acos(x) = π/2 − asin(x)`
  仍由 Forth 词条组合。经 `unary_table` 函数表调用。

当前构建（FW_VER 61，已实机验证）：16 176 / 17 408 B Flash，1 232 B 余量，317 B XRAM。
`b58`（BCD 版）、`b59`（输入回显滚动阈值，设计 06 §16.6）、`b60`（Fn 页 2 重排、RCL 压栈，
设计 02 §3.3）以及 `b61`（开机后第一次按键的时刻混入随机数状态，设计 04）均已实机验证
通过（2027-01）。

## 构建

需要 [PlatformIO](https://platformio.org/)（`pio` 命令，`intel_mcs51`
平台会拉取 SDCC 工具链）。

```sh
pio run                # 编译，输出 .pio/build/STC8G1K17/firmware.hex
pio run -t upload      # 通过 stcgal 烧录（需串口，会自动断电重启进入 ISP）
```

编译选项 `--stack-auto --nogcse` 见 `platformio.ini`；`--stack-auto`
必须同时传给链接器（`extra_scripts/link_flags.py`）。
常数表 `src/bcd_consts.h/.c` 由 `tools/gen_consts.py` 生成（`--check` 可校验是否过期）。

## 主机侧测试

`tools/host-tests/`：BCD 数学库精度（对照 libm `long double`）、四则运算
正确舍入验收（Python `decimal`，`check_decimal.py`）、Forth 字典行为
（输入规则、Page 0/1/2 规范、错误处理、随机数）、显示格式化与 IO 段码。
一键运行 `tools/host-tests/run.sh`，说明见其 [`README.md`](tools/host-tests/README.md)。
固件还需通过模拟器回归：`python3 -m unittest discover -s tools/simulator/tests`
（Python 8051 模拟器运行真实 `firmware.hex`）。

## 文档与目录结构

| 路径 | 内容 |
|---|---|
| `src/` | 固件源码：`main.c`（主循环）、`forth.c`（解释器与字典）、`bcd.c`/`bcd_consts.c`（BCD 基础算术与常数表）、`calc_math.c`（数学核）、`io.c`（TM1638/键盘/电源）、`display_fmt.c`（显示格式化） |
| `boards/stc8g1k17.json` | PlatformIO 板级定义 |
| `docs/manual.html` | 使用者手册（单页 HTML） |
| `docs/HARDWARE.md` | 硬件方案与电路图核对文档 |
| `docs/design/` | 设计文档：01 `float` 数值方案（已被 06 取代）、02 操作集与键盘、03 代码复用评估、04 随机数、05 线程码、06 BCD 浮点重构、07 BCD 重构的取舍与维护指南 |
| `docs/feature-notes.md` | 功能介绍素材（按键序列示例等） |
| `docs/keycaps.pdf` | 键帽纸打印文档（生成脚本 `tools/keycaps/`） |
| `tools/host-tests/` | 主机侧测试（`run.sh`） |
| `tools/gen_consts.py` | BCD 常数表生成器 |
| `tools/simulator/` | Python 8051 模拟器与回归测试 |
| `archive/` | 原版固件冻结快照（git 标签 `original-firmware`，仅供参考，请勿修改） |

## 未实现

存储器操作 `M+ M- M* M/`、`x↔M` 与 `VIEW` 尚未实现；
Fn 页 2 的 5 个预留位（S12、S17～S20）按下时蜂鸣。

## 许可证

本项目以 **GNU General Public License v3.0 only（GPL-3.0-only）**
发布，详见 [`LICENSE`](LICENSE)。

Copyright (C) 2025–2026 BG1REN \<bg1ren@qsl.net\>

`include/stc15.h` 为 STC15 系列 SFR 寄存器头文件，仅作寄存器定义使用，
不属于本项目原创代码。
