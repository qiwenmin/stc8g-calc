# STC8G 计算器固件模拟器

在 Python 中模拟 STC8G1K17（增强型 8051）的 CPU 与外设，
直接加载已编译的 `firmware.hex` 并运行真实固件——
计算器逻辑全部来自固件本身，模拟器不重写任何计算逻辑。

## 组件

| 文件 | 说明 |
|---|---|
| `hexloader.py` | Intel HEX 加载器（校验和、扩展地址记录、64 KiB 代码映像） |
| `cpu.py` | MCS-51 CPU：派发表执行、Timer2 中断、SDCC/STC 扩展编码 |
| `tm1638.py` | TM1638 数码管/键盘外设模型（位平面、0x42 读键盘） |
| `machine.py` | CPU + TM1638 + P3 口 + 电源锁存；后台线程实时运行 |
| `gui.py` | Tkinter 图形界面：七段数码管 + 键盘。键帽所在页直接读固件 `main.c` 的 `page`（IRAM 全局 `_page`，经 `firmware.map` 定位），切页/回 Page 0 规则不在 Python 里重复 |

## 使用

```sh
pio run                                    # 先编译固件
python3 -m tools.simulator.gui             # 图形界面（默认固件路径）
python3 -m tools.simulator.gui <hex>       # 指定固件文件
```

也可以在代码中使用：

```python
from tools.simulator.machine import Machine

m = Machine('.pio/build/STC8G1K17/firmware.hex')
m.run_until_ms(1500)          # 同步运行到 1500 模拟毫秒
print(m.display_text())       # ' 0.000 00'
m.press(12, hold_ms=120, gap_ms=60)   # 按键（TM1638 键号）
```

后台实时模式（GUI 使用）：`m.start()` 后以墙钟节流运行，
按键 `key_down()` / `key_up()` 的按住时长对应模拟毫秒，
长按关机（800 ms）与 Fn 长按预览按固件逻辑工作。

## 测试

```sh
python3 -m unittest discover -s tools/simulator/tests -v
```

## 已验证行为

- 上电横幅 `b61` → ` 0.000 00`（BCD 版，FW_VER 61，9 位有效数字）
- 9 位有效数字输入/运算（`123456789 Enter 1 +` → ` 123.5 06`，第 10 位起忽略）、`1 EE 99` 合法、
  `999999999 EE 99` 溢出、Fn 长按 7 位预览
- 模拟器以 SDCC 自带的 ucsim 为参考逐指令差分校验（`RL A` 曾被误实现为 `RLC A`，已修复）
- 数字/小数点输入、Enter 入栈、四则运算（如 1.3 + 2 = 3.300）
- 输入回显：位置 0 符号 + 7 个字符，第 8 个字符起右对齐滚动（`12345678` → ` 2345678`，
  `123456789 EE 91` → ` 6789E91`）；旧固件阈值 > 8 使第 8 个字符不可见，FW_VER 59 修正
- 大指数输入溢出显示 `E-0F`、保留栈；RNDI 组合词条在错误后停止
- 指数最多接受两位，第三位及之后的数字被忽略；`1 EE 129` 等同于 `1 EE 12`
- Fn 页 2 按主题分行：STO/RCL/X↔Y、CLX/CLST/DROP/ROLL、SEED/RND/RNDI/—、
  INT/FRAC/ABS/x!、整行预留；S4 短按 X↔Y、长按关机
- 单存储器 STO/RCL（HP 语义）：STO 提交输入不动栈，RCL 提交输入后把 M 压入 X；
  `0 STO` 清 M；输入溢出时 STO/RCL 都保持旧 M 与原栈
- 随机数：`SEED 42` 后 `RND` 序列与主机测试一致，`RNDI [1,3]` 首个结果 2；开机后第一次按键
  的时刻不同则开机序列不同、相同则相同（`test_boot_sequence_depends_on_first_key_time`）
- S4 短按 DEL、长按关机、断电后短按上电
- Fn 页一次性对**每个键**成立，S4 也不例外（页 1 的 C、页 2 的 X↔Y/ROLL 执行后回 Page 0）；
  长按 Fn 只预览不切页（`test_fn_page_is_one_shot_for_every_key`，经 `_page` 断言）。GUI 曾自行
  按 key_id 扣算页并把键 3 排除在外，导致 Fn 页按 C/FRAC 后键帽停留在 Fn 页，已改为直接读固件
- Timer2 1 ms 中断（`wait_ms`、空闲关机计时）
- 静态 XRAM 地址从 `.rel`/`.asm` 和 `firmware.map` 推导，测试不写死布局
