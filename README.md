# STC8G RPN 计算器

基于 STC8G1K17（8051，17 KB Flash，1 KB XRAM）的 RPN 科学计算器。
TM1638 驱动 8 位数码管 + 19 键矩阵，另有一个电源键（S4）。

设计文档在 `docs/design/`，硬件分析在 `docs/HARDWARE.md`。
原版固件快照在 `archive/`（git tag `original-firmware`）。

## 实现架构：最小 Forth + threaded code

固件由一个最小 Forth 解释器驱动（`src/forth.c`）：

- **内循环 NEXT**：从 code 空间的代码域（CFA 函数指针数组）逐个取 CFA 并调用原语；
  词条是 CFA 数组（threaded code），以 `p_exit` 结束。无名字表、无文本解释。
- **原语**（约 35 个）：输入编辑、栈操作、`COMMIT/SAVE/CHECK`（一元函数统一骨架）、
  四则、`x^y`/`root`、DRG、常数等。全部 46 个按键动作共用 5 个共享词条
  （`w_unary`/`w_binop`/`w_digit`/`w_lit`/`w_powroot`）+ 14 个单原语词条，
  参数经 `forth_press` 从 `key_words[页][键]` 表取出后由 `param` 寄存器传入。
- **主循环**（`src/main.c`）只负责按键扫描、Fn/S4 长按（切页/全精度预览/关机）
  与空闲关机，其余动作全部是字典词条。
- 数学核 `src/calc_math.c` 只保留基本核：`exp`/`ln`/`atan`/`sqrt`/`cos`/`tan`
  与 `pow`/`x!`。`sin`、`acos`、`log10`、`10^x` 全部由 Forth 词条组合实现：
  `sin(x) = cos(x − π/2)`、`acos(x) = π/2 − asin(x)`、
  `log10(x) = ln(x)/ln10`、`10^x = exp(x·ln10)`（`cos` 核只做一次归约，
  `reduce_cos` 折叠到 `[0, π/2]`）。经 `unary_table` 函数表调用。

当前体积 16574 / 17408 B（基线 17349 B）。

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
| x²   | EXP  | 10^x | x^y  |
| SQRT | LN   | LOG  | root |

- `C`（S4 短按）：清除整个输入，栈不变。
- `DRG`：循环 `DEG → RAD → GRAD`，默认 DEG。
- `x^y`：`2 Enter 3 Fn x^y` = 8。`root`：`27 Enter 3 Fn root` = 3。

### Fn 页 2（栈操作）

| Fn   | ⇄    | DROP | ROLL |
|------|------|------|------|
| CLX  | CLST | INT  | FRAC |
| ABS  | x!   |      |      |
|      |      |      |      |
|      |      |      |      |

按键 `Fn Fn ⇄` 等。`ROLL` 在 S4（短按）。预留位按下蜂鸣。

## 显示

工程计数法：符号位 + 4 位有效数字（小数点位置随量级）+ 指数符号 + 两位指数。
例：`123456` 显示 ` 123.5 03`，`-0.0012345` 显示 `-1.234-03`。

错误码：`E-D0`（除零类）、`E-B0`（域错误）、`E-0F`（溢出）。
错误时栈不变，蜂鸣一次，下一键恢复。

## 数值

IEEE-754 单精度（`float`），7 位有效数字输入，范围 ±3.4×10³⁸。
超越函数为手写实现（`src/calc_math.c`），精度约 5e-6（相对）。

## 构建

```sh
pio run                # 编译，输出 .pio/build/STC8G1K17/firmware.hex
pio run -t upload      # 通过 stcgal 烧录（需串口，会自动断电重启进入 ISP）
```

编译选项 `--stack-auto --nogcse` 见 `platformio.ini`；`--stack-auto`
必须同时传给链接器（`extra_scripts/link_flags.py`），否则浮点库参数读错。

## 主机侧测试

`tools/host-tests/`：数学精度（对照 libm `double`）、Page 0 / Page 1+2 规范。
运行方法见其 `README.md`。

## 未实现

存储器操作（`M+ M- MR MC M* M/ STO`）与 `VIEW`：Flash 已用尽
（17 349 / 17 408 B），需换 Flash 更大的型号。
