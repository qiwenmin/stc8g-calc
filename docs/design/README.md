# 新固件设计文档

新实现的设计过程记录。硬件依据：`../HARDWARE.md`（含电路图
`../schematic.jpg` 核对结果）。设计全部完成后统一 review，
通过后再编码。

| 文档 | 主题 | 状态 |
|---|---|---|
| [01-numerics.md](01-numerics.md) | 数值表示与运算（7 位有效数字：SDCC `float` + 手写超越函数、输入/显示、基本运算、精度与 Flash 预算） | 已实现（设计稿已落地，FW_VER 43） |
| [02-operations-and-keyboard.md](02-operations-and-keyboard.md) | 支持的操作集与键盘布局（主页面 + 2 个 Fn 页、右列恒定、S4 三用、输入与电源规则） | 已实现（设计稿已落地，FW_VER 43） |
| [03-code-reuse-evaluation.md](03-code-reuse-evaluation.md) | 原固件代码复用评估 | 已完成 |
| [04-random.md](04-random.md) | 随机数：`RND`/`RNDI`/`SEED`（xorshift32、种子与区间决策） | 已实现（FW_VER 43） |
| [05-thread-code.md](05-thread-code.md) | 键位功能全部走 colon 线程码：编码分段、组合词条与 `RNDI` 线程码 | 已实现（FW_VER 43） |
| （待写） | RPN 栈与主循环（栈语义、Fn 页、错误处理、电源管理） | 未开始 |
| （待写） | 构建与验证（工具链选项、测试向量、Flash/RAM 预算复核） | 未开始 |

原固件源码已冻结备份于 `../../archive/original-firmware-1788242/`
（git 标签 `original-firmware`），设计阶段不以其代码为依据。
