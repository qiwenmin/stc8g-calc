# 主机侧测试

在 PC 上用 gcc 编译固件中的纯逻辑部分（不涉及硬件），与 `double` 参考值比对。

## 文件

| 文件 | 内容 | 依赖 |
|---|---|---|
| `test_float_math.c` | 数学库精度（对照 libm `double`）与错误码 | `src/calc_math.c` |
| `test_page0.c` | Page 0 规范（文档 02 §5 输入规则、§2.1 栈语义） | `src/calc_math.c`, `mock_io.c` |
| `test_page1.c` | Page 1 规范（文档 02 §2.2） | `src/calc_math.c` |
| `mock_io.c/.h` | 显示缓冲的桩实现，用于 `display_fmt.c` | — |

`test_page0.c`/`test_page1.c` 通过正则从 `src/main.c` 提取函数体（见各文件头部的
状态变量声明），**修改 `main.c` 的函数签名后需同步更新测试文件**。

## 运行

```sh
cd tools/host-tests
gcc -O1 -Wall -I. -I../../src test_float_math.c ../../src/calc_math.c -lm -o /tmp/t1 && /tmp/t1
gcc -O1 -Wall -I. -I../../src test_page1.c     ../../src/calc_math.c -lm -o /tmp/t2 && /tmp/t2
gcc -O1 -Wall -I. -I../../src test_page0.c     ../../src/calc_math.c mock_io.c -o /tmp/t3 && /tmp/t3
```

## 已知限制（float 格式固有，非 bug）

- `TAN` 在奇点附近（`|tan| > 30`，离 90° 差 0.03° 以内）相对误差可达 1e-4：
  输入 float 的舍入被 tan 的导数放大。
- `EXP`/`10^x` 相对误差 ≤ 5e-6（泰勒 + 2^k 乘法的累积舍入）。
- `SQRT` 走 `EXP(0.5·LN x)`，相对误差 ≤ 5e-6（为省 0.8 KB Flash 放弃牛顿迭代）。

以上均远低于 4 位显示的分辨率。
