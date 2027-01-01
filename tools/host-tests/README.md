# 主机侧测试

在 PC 上用 gcc 编译固件中的纯逻辑部分（不涉及硬件），与 `double` 参考值比对。

## 文件

| 文件 | 内容 | 依赖 |
|---|---|---|
| `test_float_math.c` | 数学库精度（对照 libm `double`）与错误码 | `src/calc_math.c` |
| `test_forth.c` | Forth 字典行为：输入规则、Page 0/1/2 规范、错误处理、随机数（`SEED` 序列确定性、`RND` 区间、`RNDI` 线程码序列）、单存储器 STO/MR/MC、大指数非有限值溢出与栈恢复 | `src/forth.c`, `src/calc_math.c`, `src/display_fmt.c`, `mock_io.c` |
| `test_display_fmt.c` | 显示格式化：工程计数法（ndig=4）与全精度（ndig=7）、进位溢出、指数边界、错误码 | `src/display_fmt.c`, `src/calc_math.c`, `mock_io.c` |
| `test_io.c` | TM1638 字符到段码映射：与 FW_VER 49 的旧表逐字符比较全部 256 种输入 | `src/io.c`，硬件寄存器由 `stc15.h` 桩替代 |
| `stc15.h` | 主机测试的 SFR/SBIT 桩，仅用于编译 `src/io.c`；目标机仍使用 `include/stc15.h` | — |
| `mock_io.c/.h` | 显示缓冲的桩实现（`cap_buf`），外加 `io_millis`/`io_beep` 桩 | — |

`test_forth.c` 通过 `forth_press(page, key_id)` 模拟按键，页/key_id 布局
见 `src/forth.c` 的 `key_bytes` 表；用 `forth_stack(i)` 断言栈状态，
用测试用 `forth_memory()` 断言 M。

## 运行

```sh
cd tools/host-tests
gcc -O1 -Wall -I. -I../../src test_float_math.c ../../src/calc_math.c -lm -o /tmp/t1 && timeout 30 /tmp/t1
gcc -O1 -Wall -I. -I../../src test_forth.c ../../src/forth.c ../../src/calc_math.c \
    ../../src/display_fmt.c mock_io.c -lm -o /tmp/tf && timeout 30 /tmp/tf
gcc -O1 -Wall -I. -I../../src test_display_fmt.c ../../src/display_fmt.c \
    ../../src/calc_math.c mock_io.c -lm -o /tmp/tdf && timeout 30 /tmp/tdf
gcc -O1 -Wall -fcommon -I. -I../../src test_io.c ../../src/io.c stubs.c \
    -o /tmp/tio && timeout 30 /tmp/tio
```

## 已知限制（float 格式固有，非 bug）

- `TAN` 在奇点附近（`|cos| < 0.05`）相对误差可达 1e-4：
  输入 float 的舍入被 tan 的导数放大。`test_float_math.c` 对该区间
  只要求结果有界（不比精度），精确奇点（90° 等）仍要求报 `E-D0`。
- `EXP`/`10^x` 相对误差 ≤ 5e-6（泰勒 + 2^k 乘法的累积舍入）。
- `SQRT` 走 `EXP(0.5·LN x)`，相对误差 ≤ 5e-6（为省 0.8 KB Flash 放弃牛顿迭代）。

以上均远低于 4 位显示的分辨率。
