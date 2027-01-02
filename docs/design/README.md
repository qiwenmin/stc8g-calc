# 新固件设计文档

新实现的设计过程记录。硬件依据：`../HARDWARE.md`（含电路图
`../schematic.jpg` 核对结果）。设计全部完成后统一 review，
通过后再编码。

| 文档 | 主题 | 状态 |
|---|---|---|
| [01-numerics.md](01-numerics.md) | 数值表示与运算（7 位有效数字：SDCC `float` + 手写超越函数、输入/显示、基本运算、精度与 Flash 预算） | 已实现（FW_VER 43）；**数值部分已被 06 取代**（FW_VER 57，58 起为 9 位），其余仍有效 |
| [02-operations-and-keyboard.md](02-operations-and-keyboard.md) | 支持的操作集与键盘布局（主页面 + 2 个 Fn 页、右列仅属主页面、S4 三用、输入与电源规则；§3.3 Fn 页 2 按主题分行，STO/RCL 为 HP 语义） | 已实现并实机验证（FW_VER 60 的页 2 新排列，2027-01） |
| [03-code-reuse-evaluation.md](03-code-reuse-evaluation.md) | 原固件代码复用评估 | 已完成 |
| [04-random.md](04-random.md) | 随机数：`RND`/`RNDI`/`SEED`（xorshift32、种子与区间决策；FW_VER 61 起开机后第一次按键的时刻混入状态） | 已实现（FW_VER 61 待实机确认） |
| [05-thread-code.md](05-thread-code.md) | 键位功能全部走 colon 线程码：编码分段、组合词条与 `RNDI` 线程码 | 已实现（FW_VER 43；FW_VER 60 `colon_words` 30 项） |
| [06-bcd-math-refactor.md](06-bcd-math-refactor.md) | BCD 浮点重构：十进制浮点（`bcd_t`/`wbcd_t`；设计稿 12 位，FW_VER 58 起公开 9 位、13 位工作精度）、全部数学核重写、分段角度规约、随机数新格式、Flash 预算 | 已实现并实机验证通过（FW_VER 58，分支 `feat/bcd-math-refactor`）；12 位版实现差异见 §15，9 位调整见 §16，硬件验证见 §16.5 |
| [07-bcd-rationale.md](07-bcd-rationale.md) | BCD 重构的取舍与维护指南：数值表示、调用约定（SDCC 开销实测）、四则与超越函数逐项的采用/否决理由、SDCC 代码生成经验、Flash/RAM 账目、验证体系、维护速查 | 已完成（FW_VER 58，实机验证通过） |
| （待写） | RPN 栈与主循环（栈语义、Fn 页、错误处理、电源管理） | 未开始 |
| （待写） | 构建与验证（工具链选项、测试向量、Flash/RAM 预算复核） | 未开始 |

原固件源码已冻结备份于 `../../archive/original-firmware-1788242/`
（git 标签 `original-firmware`），设计阶段不以其代码为依据。
