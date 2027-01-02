# 主机侧测试

在 PC 上用 gcc 编译固件中的纯逻辑部分（不涉及硬件），与参考值比对。
一键运行（BCD 数学库、Forth 字典、显示、IO、decimal 精确验收）：

```sh
tools/host-tests/run.sh            # 可选参数：decimal 随机向量数（默认 5000）
```

## 文件

| 文件 | 内容 | 依赖 |
|---|---|---|
| `test_bcd_math.c` | BCD 数学库：四则、舍入/下溢/溢出、`sqrt`/`ln`/`log10`/`exp`/`10^x`/三角（三种单位、大角度）/反三角/`pow`/`root`/`x!`/`INT`/`FRAC`、常数、随机数序列；与 libm `long double`（x86 80 位）参考值比较，误差以 ulp(9) 计 | `src/bcd.c`、`calc_math.c`、`bcd_consts.c` |
| `check_decimal.py` | 四则运算的**正确舍入验收**：Python `decimal`（prec=40）算出 9 位结果，经 ctypes 调用 gcc 编译成共享库的固件数学库逐位比较。`+ − ×` 实测逐位相同，`÷` 允许 ≤ 1 ulp（内部先舍入到 13 位再舍入到 9 位，极端情形有双舍入） | 同上 + ctypes |
| `test_forth.c` | Forth 字典行为：输入规则（9 位有效数字、第 10 位起忽略、`EE 99` 合法、溢出/下溢）、Page 0/1/2 规范、错误处理、单存储器、随机数（`SEED` 序列、`RND` 区间、`RNDI` 线程码序列） | `src/forth.c`、`bcd.c`、`calc_math.c`、`bcd_consts.c`、`display_fmt.c`、`mock_io.c` |
| `test_display_fmt.c` | 显示格式化：工程计数法（ndig=4）与全精度（ndig=7）、进位溢出、指数边界 ±99 | `src/display_fmt.c`、`bcd.c`、`calc_math.c`、`mock_io.c` |
| `test_io.c` | TM1638 字符到段码映射 | `src/io.c`，硬件寄存器由 `stc15.h` 桩替代 |
| `stc15.h` | 主机测试的 SFR/SBIT 桩，仅用于编译 `src/io.c` | — |
| `mock_io.c/.h` | 显示缓冲的桩实现（`cap_buf`），外加 `io_millis`/`io_beep` 桩 | — |
| `rnd_model.py` | 随机数参考模型（与 `math_random_seed_bcd`/`math_random`/`math_random_mix` 逐位一致），生成 `SEED n` 后的期望序列 | — |
| `size_report.py` | 按函数统计固件 Flash 占用（重新汇编 `.pio/build/.../*.asm` 取 `.lst` 地址） | 先 `pio run` |

`test_forth.c` 通过 `forth_press(page, key_id)` 模拟按键，页/key_id 布局
见 `src/forth.c` 的 `key_bytes` 表；用 `forth_stack(i)` 断言栈状态
（与 9 位十进制串逐位比较），用 `forth_memory()` 断言 M。

## 手动运行

```sh
cd tools/host-tests
gcc -O1 -Wall -I. -I../../src -o /tmp/tb test_bcd_math.c ../../src/bcd.c \
    ../../src/calc_math.c ../../src/bcd_consts.c -lm && /tmp/tb
gcc -O1 -Wall -I. -I../../src -o /tmp/tf test_forth.c ../../src/forth.c ../../src/bcd.c \
    ../../src/calc_math.c ../../src/bcd_consts.c ../../src/display_fmt.c mock_io.c -lm && /tmp/tf
gcc -O1 -Wall -I. -I../../src -o /tmp/tdf test_display_fmt.c ../../src/display_fmt.c \
    ../../src/bcd.c ../../src/calc_math.c ../../src/bcd_consts.c mock_io.c -lm && /tmp/tdf
gcc -O1 -Wall -fcommon -I. -I../../src -o /tmp/tio test_io.c ../../src/io.c stubs.c && /tmp/tio
python3 check_decimal.py 5000
```

## 精度基线（FW_VER 58，9 位，主机实测）

| 函数 | 最差误差（ulp = 第 9 位 1 个单位） |
|---|---|
| `+ − ×` | 0（与 `decimal` 正确舍入逐位相同，~14 500 向量） |
| `÷` | 1（4/4 852 向量为 13 位→9 位双舍入） |
| `sqrt`/`ln`/`log10`/`10^x`/三角/反三角/`pow`/`root`/`x!` | ≤ 0.54 |
| `exp` | 0.62 |

设计 06 §2 的验收线是超越函数 ≤ 5 ulp，实测全部 ≤ 0.62 ulp（9 位内基本正确舍入）。

## 已知限制

- `long double` 参考值本身只有 64 位尾数，输入的二进制舍入在 `+ −` 的
  抵消与 `× ÷` 的半单位处会被放大：`test_bcd_math.c` 按误差估计跳过
  这些情形（打印跳过数），由 `check_decimal.py` 用 `decimal` 精确判定。
- 三角函数在函数零点附近（如 `sin(6.28318531)`）的参考值同样受
  `long double` 输入舍入限制，这些用例的期望值由 Python `decimal` 预先算好。
- 大角度（|x| > 10⁷）用分段规约，只保证结果有界、精度随 |x| 退化
  （输入本身只有 9 位，物理上不可避免；设计 06 Q12）。
