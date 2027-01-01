# 03：现有代码复用评估（实现前）

- 分支：`rewrite/float-7digit`（自 `main` @ `1788242` 切出；
  原固件已冻结备份于 `archive/` 与 git 标签 `original-firmware`）
- 依据：`01-numerics.md`（7 位 `float` + 手写超越函数）与
  `02-operations-and-keyboard.md`（主页面 + 2 个 Fn 页）
- 原则：硬件相关代码（TM1638、键盘扫描、电源、时基）尽量
  保留；与旧数值/按键模型耦合的代码按新方案重写或删除。
- 原固件规模：Flash 7839 B（`.pio/build/STC8G1K17/firmware.mem`）。

## 1. 总览

| 文件 | 处置 | 理由（摘要） |
|---|---|---|
| `include/stc15.h` | **保留**（不动） | SFR 寄存器定义，与数值方案无关 |
| `src/compat.h` | **保留**（不动） | SDCC/GCC 兼容宏 |
| `src/io.h` / `src/io.c` | **保留为主，局部修改** | TM1638 驱动、键盘扫描、电源锁存、Timer2 时基已验证可用；需补段码 `G`/`R`、蜂鸣器、内部 RAM |
| `src/util.h` / `src/util.c` | **部分保留** | `delay_us` 保留（TM1638 位操作依赖）；`delay_100ms`/`delay_50ms` 删除（忙循环 hack，新主循环用 `io_millis`） |
| `src/uart.h` / `src/uart.c` | **删除** | 板上 P3.0/P3.1 标 × 无外部路径（见 `HARDWARE.md`）；旧固件仅作调试打印 |
| `src/tinymath.h` / `src/tinymath.c` | **删除** | 依赖 `<math.h>` 的 `logf`（libm，新方案禁止）；仅 `sin`（角度制）与 `sqrt`（走 `exp(0.5·logf)`），缺 `cos/tan/ln/exp/log/x^y/root` |
| `src/main.c` | **重写**（仅抢救孤立辅助函数） | 旧按键模型（2 页、Fn 长按高精度、BS 长按关机）、旧 `EE` 栈运算、工程计数法显示、输入缓冲模型均与新设计冲突 |
| `platformio.ini` / `boards/stc8g1k17.json` | **保留**（不动） | 构建配置与板级定义正确 |
| `docs/`（设计文档） | **保留** | 已成为新实现的规格 |

新增文件：`src/calc_math.h/.c`（`float` 超越函数 + 基本运算
辅助）、`src/display_fmt.h/.c`（工程计数法格式化）。

## 2. 逐文件评估

### 2.1 `include/stc15.h`、`src/compat.h` —— 保留

纯寄存器定义与兼容层，不含业务逻辑。

### 2.2 `src/io.h` / `src/io.c` —— 保留为主，局部修改

**保留**（已按原理图核对，工作正常）：

- TM1638 位操作与命令层：`tm1638_write_byte/cmd/data`、
  `receive()` 键盘回读、`update_display()` 的段/位转置输出。
- `io_display_put_char/put_dot/clear/update`、
  `io_display_brightness/on` 接口。
- `io_key()`：键盘位重映射 + S4（P3.2）检测；位编码原样
  保留（见 §3 风险项）。
- `io_power_on()`：P3.7 电源自锁；`io_millis()` + Timer2
  1 ms 中断时基；`io_init()` 引脚配置（P3.7 推挽、P3.2
  准双向）。

**修改**：

1. `get_segment()` / `char_to_segment`：新增 `G`（0x7D）与
   `R`（0x50）段码。`VIEW` 显示 `RAD`/`GRAD` 需要，错误码
   仍只用 `0-9/A-F`（01 §2、02 §2.5）。
2. 新增 `io_beep(void)`：LS1 为无源蜂鸣器，P3.3 输出约 4 kHz 方波
   经 Q1（PNP）驱动，阻塞 100 ms（02 §7：错误与预留位短鸣）。
   `io_init()` 需把 P3.3 设为推挽输出并初始化为高（关断）。
3. `display_buf` 由 `__xdata` 改为内部 RAM：原固件只用了
   16 B XRAM（`.mem` 文件），新设计不用 XRAM（01 §9）。
4. `io_key()` 保持电平返回；长按（S4 ≥ 800 ms 关机）与
   按键边沿检测移入新主循环（用 `io_millis` 轮询），
   `io.c` 不感知长按。

### 2.3 `src/util.h` / `src/util.c` —— 部分保留

- 保留 `delay_us()`：TM1638 位操作时序依赖。
- 删除 `delay_100ms()` / `delay_50ms()`：忙循环、精度差
  （源码自带 TODO），新主循环的等待（上电稳定、蜂鸣、
  Fn 横幅）一律用 `io_millis()` 轮询。

### 2.4 `src/uart.h` / `src/uart.c` —— 删除

原理图上 P3.0/P3.1 标 `×` 无外部连接，UART 在本板上没有
物理出路；旧固件只用它打印启动横幅与 `x` 调试值。删除后
同时省去 Timer1 波特率发生器与串口中断（约 400-600 B）。

### 2.5 `src/tinymath.h` / `src/tinymath.c` —— 删除

- `#include <math.h>` 并调用 `logf`：新方案禁止 libm
  （01 §2 的 grep 闸门）。
- `tm_sinf` 固定角度制、无 `DRG`；`tm_sqrtf` 走
  `exp(0.5·logf(x))`，精度与速度都差；`tm_exp` 已注释掉。
- 缺 `COS/TAN/LN/EXP/LOG/10^x/x^y/root/INT/FRAC`。
- 仅借鉴思路（不抄代码）：Taylor 级数递推与牛顿迭代结构；
  新模块 `calc_math.c` 按 01 §6 重写为 `float` 版本，并用
  `math_err` 状态码代替 `NAN` 返回值。

### 2.6 `src/main.c` —— 重写

**抢救**（孤立辅助，逻辑正确）：

- `get_first_key_index()`：取 32 位键掩码最低置位。
- `pick_digit()`；`display_str()`（改为走 `display_fmt`）。
- `log10fi()` / `scale10f()` 的思路（改写为 `float` 的
  十进制指数估计与 `x·10^n` 缩放，**注意旧 `scale10f`
  的符号语义是反的**：`n>=0` 时除以 10，新版统一为
  `scale10f(x, n) = x * 10^n`）。
- 栈移动的骨架（`Enter` 推栈、运算后 `Y←Z, Z←T`）。

**修改/删除**（与新设计冲突）：

| 旧行为 | 新设计 | 处置 |
|---|---|---|
| `EE`：`y × 10^round(x)` 栈运算 | `EE` 进入指数输入模式（02 §5.4） | 删除 `fn_ee`，输入缓冲扩展为 mantissa + 指数两段 |
| `+/-`：先入栈再取负 `X` | 输入中翻转输入符号；无输入才取负 `X`（02 §2.1） | 重写 `fn_chs` |
| `Fn` 长按显示高精度数值 | `Fn` 长按无操作；高精度查看改由 Fn 页 2 的 `VIEW`（02 §4.2、§2.3） | 删除长按分支，改为切页横幅 |
| `BS` 长按关机（显示 `0FF`） | S4 长按 ≥ 800 ms 关机，任何页面（02 §6） | 删除 `fn_bs` 长按；关机检测移入主循环 |
| 2 页 `prog_map`、右列恒定 | 3 页、Fn 页右列全部重映射（02 §3） | 新建 3×20 映射表 + 按页分发 |
| `display_value` 恒工程计数法 + `full_precision` | 工程计数法（符号+4 位有效数字+指数，01 §4.2） | 拆出 `display_fmt.c` |
| 输入缓冲 8 位、点用 `0x80` 标志 | 7 位 mantissa + 指数段、`+/-` 符号位、`.` 字符（02 §5） | 重写输入编辑 |
| `in_err` 全局 + 主循环后置刷新 | 错误状态机：域检查先行、栈不变、蜂鸣、下一键清除（02 §2.5） | 重写错误处理 |
| 空闲 30 s 调用 `io_power_on(false)` 但继续循环 | 60 s 无按键关机并停机（02 §6） | 修复 |
| `print_float_to_uart`、启动横幅 | 无 UART | 删除 |

## 3. 风险项（实现时必须先核对）

1. **键位编码**：`io_key()` 的位编码是 `(K-1)·8 + SEG`
   形式，而旧 `prog_map` 按视觉行优先序号（0-19）编排。
   两者是否一致取决于键盘实际连线，**仅从代码静态无法
   确认**。实现时保留 `io_key()` 原样，dispatch 表沿用旧
   `prog_map` 的 key_id 语义（假设 key_id = 视觉行优先
   序号），并以原理图（`docs/schematic.jpg` / `HARDWARE.md`）
   核对；若不一致，只需改一张映射表。
2. **S4 识别**：`io_key()` 中 S4 对应 bit 3（行 1 列 4）。
   新主循环以此区分长按关机与短按（`÷`/`C`/`FRAC`），
   其余键一律按下沿触发。
3. **常数键语义**：`π`/`e` 在 02 §2.2 写为"输入中先入栈，
   然后替换 `X`，不入栈"。实现按字面：先推输入、再把
   `X` 替换为常数（常数本身不推栈）。若评审认为应改为
   "丢弃输入、直接 `X = π`"（HP 式），只需改一处。
4. **`float` 脏状态**：SDCC 除零得 `Inf`、0/0 得 `NaN`。
   新设计以"域检查先行 + `finite()` 检查"兜底（01 §2），
   实现时每个运算入口都必须过域检查。
5. **TM1638 时序**：`delay_us(2)` 的位操作沿用旧实现
   （已在硬件上工作），不重调。

## 4. 新实现结构

```
src/
├── main.c          # 状态机：页面/输入/栈/存储器/DRG/VIEW/错误/电源
├── calc_math.h/.c  # float 超越函数（SIN/COS/TAN/ASIN/ACOS/ATAN/
│                   # LN/LOG/EXP/10^x/x^y/root/x!/SQRT/INT/FRAC）
├── display_fmt.h/.c# 工程计数法 + 字符串/角度单位显示
├── io.h/.c         # TM1638 + 键盘 + 电源 + 时基 + 蜂鸣器（修改后）
├── util.h/.c       # 仅 delay_us
├── compat.h        # 不动
└── include/stc15.h # 不动
```

构建：`pio run`（`platformio.ini` 不动）。验证：01 §8 的
主机侧测试（超越函数用 `double` 参考比对）+ grep 闸门
（禁 `double`/`<math.h>`/`printf`）+ 链接 `.map` 复核
Flash ≤ 9 000 B。

## 5. 实现状态（分支 `rewrite/float-7digit`）

### 5.1 Page 0（已完成，硬件验证通过）

- 全部键：数字、`.`、`+/-`、`EE` 指数输入、`DEL`、`Enter`、
  `+ − × ÷`、S4 短按 `DEL`/长按关机、60 s 空闲关机、Fn 长按
  全精度预览。工程计数法显示、输入回显右对齐滚动、
  `E-D0`/`E-0F` 错误与蜂鸣。
- 主机侧规范测试 40 项（`tools/host-tests/test_page0.c`）。

### 5.2 Page 1（已完成，硬件验证通过）

- 全部 19 键：`π e C` / `SIN COS TAN DRG` / `ASIN ACOS ATAN 1/X` /
  `x² EXP 10^x x^y` / `SQRT LN LOG root(x,y)`。
- Fn 页为一次性前缀键（HP 风格）：Fn 页按键执行后自动回 Page 0。
  一元函数用函数指针表 `math_fns[14]`（含 Page 2 的 `x!`）+ 键→操作表 `page1_op[20]`
  分发；二元函数 `binary_fn(is_root)` 在入栈前做域检查（错误时
  栈不变）；`π`/`e` 作为新值入栈（`2 π` ≡ `2 Enter π`）。
- 数学库精度：主机侧 2 424 项检查（`test_float_math.c`），
  仅 5 项 `TAN` 奇点附近为 float 固有限制。Page 1 + Page 2 规范
  59 项（`test_page1.c`）全部通过。
- 构建实测：**17 349 B Flash（99.7%）、余量 59 B**（含 Page 2 栈操作与 x!）。

### 5.3 Page 2（栈操作与 x! 已完成，早期硬件验证）

- 早期实现包含 `⇄ DROP ROLL CLX CLST INT FRAC ABS`，用键→操作表
  `page2_op[20]` 分发；栈重排统一为 `reorder(a,b,c,d)`。当时 `ROLL`
  在 S4，由 `do_s4()` 调用 `op_roll()`；FW_VER 56 的新布局另见 02 §3.3。
- `INT`/`FRAC` 用 `trunc_16()`：`|x| ≥ 32768` 时直接返回 `x`，避免
  `(float)(int)` 溢出。
- 主机测试 52 项（`test_page1.c`，含 Page 1 与 Fn 一次性）全部通过。
- 早期 `x!`（当时 S10）已接入：非负整数，`0! = 1`，`34!` 可表示、`35!` → E-0F，
  非整数/负数 → E-B0，上限 200 防无界循环。走 `unary_op(13)`。
- 主机测试 59 项（含 `x!` 7 项）全部通过。
- 未实现：存储器 `M+ M- MR MC M* M/ STO`、`VIEW`。余量 59 B，
  存储器操作装不下，需换芯片或砍功能。

### 5.4 实现中发现并修复的问题

- Page 0 规范测试发现：(a) `mant_digit_count` 未跳过小数后的
  前导 0；(b) `mant[9]` 容量未计前导 0，扩为 `mant[17]`；
  (c) 二元运算"输入中"分支未做栈下沉；(d) 除零检查移到入栈前。
- Page 1 规范测试发现：(e) `SQRT(-1)` 未设 `last_err`（走
  `LN` 路径时 `x<0` 被当作 `x<=0` 返回 0）；(f) `fn_inv`/`fn_sq`
  不经 `math_*` 入口，沿用了上一次的 `last_err`；(g) `binary_fn`
  报错时输入已入栈，改为入栈前检查；(h) `π`/`e` 原为"替换 X"
  导致输入中的 `2` 丢失，改为正常入栈。

### 5.5 关键经验

1. **`--stack-auto` 是必需的**。之前记录的"硬件上行为异常"
   是误判——真正原因是按键滚动检测 bug 和 SDCC 优化器删除
   指数累加循环，两者均已修复。没有 `--stack-auto`，SDCC 4.x
   不做局部变量 overlay，所有溢出寄存器的变量静态分配到 DSEG，
   Page 1 的数学库需要 166 B 连续空间而不可用。
2. SDCC 4.4 优化器会把 `parse_input` 内联的指数累加循环判为
   死代码（`n` 恒 0），指数解析须单独成函数 `parse_exponent()`。
3. 按键处理采用原版的阻塞式模型（等按下→处理→等释放），
   自写的边沿检测在硬件上不可靠（滚动按键被吞）。
4. SDCC 的 `float` 运算极贵：每次 `___fsmul` 等调用 60–100 B。
   超越函数的设计应尽量减少 float 运算次数、复用核函数。
5. Flash 预算必须用链接 map 实测，编码前估计低估了 2 倍以上。
6. **PlatformIO 不把 `--stack-auto` 传给链接器**（已修复，
   `extra_scripts/link_flags.py`）。intel_mcs51 平台的 `main.py`
   只把 `build_flags` 解析进 `CCFLAGS`，`LINKFLAGS` 固定不含它。
   SDCC 的库按调用约定分目录：`small/mcs51.lib`（参数走 `_PARM_`
   静态区）与 `small-stack-auto/mcs51.lib`（参数走栈），链接器按
   自己的 `--stack-auto` 选项选库。于是 `--stack-auto` 编译的代码
   链接到了非 stack-auto 的浮点库：`___fsmul`/`___fssub`/`___fs2sint`
   从错误位置读参数、返回垃圾值。**这是之前所有"硬件异常"的唯一
   根因**（`1 EE 10` 解析为 0、按 1 显示 0、显示位错乱），而我
   一度误判为 `--stack-auto` 本身、`io_key` 重写、栈参数偏移等。
   主机测试永远无法发现此类问题。`--model-large`/`--xstack` 同理，
   脚本一并透传。
   **诊断方法**：硬件上直接写 `__xdata` 数组并回读（正常），再经
   `extract_digits` 写同一数组（不生效），定位到浮点库调用返回错误。
7. **`io_key()` 必须读满 TM1638 的 4 个字节**再释放 STB。提前
   `return` 会跳过 `STB = 1`，且 TM1638 内部指针按 4 字节一组
   推进，提前中断导致后续读键错位。
8. **调试固件必须保留 S4 长按关机与空闲关机**。本板电源是
   P3.7 软件锁存，固件若不能拉低 P3.7 就无法断电重烧。
9. **调试用的字符必须在段码表范围内**。`seg_table` 只覆盖
   `'-'`..`'b'`，`'d'`/`'K'`/`'L'` 等会显示为空白，容易误判。
11. **Flash 优化的实证结论**（本轮验证，见 01 §9.2.2）：
    - SDCC 的 `a * b` 本身已是 `___fsmul` 调用，调用点 ~25 B（push
      8 字节参数 + 装载寄存器 + 弹栈）。写包装函数不能省——调用点
      一样长。
    - **减少级数项数不省空间**（循环体只存在一次，只省运行时间）。
    - **把循环内的 `(float)(2n)·(2n+1)` 改为倒数 `__code` 表**：
      每次迭代省 2 次 `___sint2fs` + 1 次 `___fsmul`，共 −157 B。
    - 抽取只被调用 1–2 次的小函数（如 `fmod_pos`）**反而变大**
      （+133 B）：栈参数与指针的开销超过内联。
    - SDCC 自带 libm（`sinf.c`/`expf.c` 等，专为 8051），但全套
      约 11.3 KB，比手写版（7.4 KB）大 4 KB——手写决策正确，
      早期文档"没有 libm"的表述是错的，已更正。
10. **SDCC 4.4 `--stack-auto` 下 `int` 循环变量 + `(float)n` 转换
    的代码生成 bug**：`exp_core` 的 `for (n = 1; n <= 9; n++)`
    { `term = term * r / (float)n` } 中，`n = 9` 的 16 位存储漏了
    `inc r0`（高低字节都写到同一地址），且 `n` 与比较常量的临时
    槽重叠，`(float)n` 读到垃圾值，泰勒和变成 NaN（`0x7FC00000`），
    表现为 `EXP` 对所有输入返回 Inf→0，进而 `SQRT`/`ASIN`/`ACOS`/
    `ATAN` 全部出错（`0 Fn ASIN` 报 E-0F）。**规避**：循环变量用
    `uint8_t`，除数从 `__code` 表读（`inv_n[9]`），避免 `(float)n`。
    `sin_core`/`cos_core`/`ln_core`/`atan_core` 的同类循环在硬件上
    验证正确（`sin(30)=0.5`、`ln(2)` 正确），暂未改动。
    **诊断路径**：硬件上逐级显示中间值——`ln` 对、`exp` 错 →
    `k=0` 对、`pk=3F800000` 对、`sum=7FC00000`（NaN）→ 定位到循环。
