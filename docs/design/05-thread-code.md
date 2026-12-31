# 设计 05：键位功能全部走线程码

- 状态：**已实现**（分支 `feat/thread-code`，FW_VER 40）
- **修订（FW_VER 40）**：回退 FW_VER 39 的 `shift_down` 置 0 改动
  （越界修改）：二元运算/`RNDI` 恢复 `(x', 旧 Z, 旧 T, 旧 T)`。
  HP 二元运算虽一律置 0，但对齐须单独评审，不在本轮范围。
- **修订（FW_VER 38）**：`w_rndi` 改用 `p_save`/`p_recall` 暂存 `lo`，
  栈效果改为与二元运算一致的 `(x', 旧 Z, 旧 T, 旧 T)`（原版会把
  Z/T 覆盖为 `lo`）；`p_3rd` 删除。
- 前置依据：`docs/design/04-random.md`（`RNDI` 首版 C 实现 805 B）、
  `src/forth.c`（现有 colon 词条与键位编码）

## 1. 动机

原实现里按键分两条路：9 个 colon 词条经 `forth_run` 执行，
18 个 `prims[]` 单原语被 `forth_press` 直接调用。凡是“由已有键
功能组合而成”的功能（如 `sin = cos(x−π/2)`）只能手写 C 包装
函数再塞进 `prims[]`，组合的表达力停在 C 源码层。

本轮把**全部键位功能**（输入键也不例外）统一为 colon 词条：
按压按键即 `forth_run` 执行线程码，`prims[]` 与 `KB_PRIM` 彻底删除。
新增按键若可由已有原语组合而成，只需新增一个 CFA 数组，
不写新的 C 逻辑——`RNDI` 的复活即此演示（见 §3）。

## 2. 编码与分发

`key_bytes[3][20]` 仍是一字节/键，沿用 `0xA0` 分段（param ≤ 9 时
`e ≤ 0x98`，不与 `0xA0` 段重叠——注意 `KB(0,8)`（x²）恰为 `0x80`，
用 bit7 作分段标志会与 param 8/9 冲突，故不改分段规则）：

| 编码 | 含义 |
|---|---|
| `KB(idx, param)`（`e < 0xA0`） | 带参数词条：低 4 位 `colon_words` 索引（0..8），高 4 位 `param` |
| `KBW(word)`（`e ≥ 0xA0`） | 无参数词条：索引 `9 + (e − 0xA0)`（9..27），`param` 恒为 0 |

`forth_press` 统一为：查表 → `forth_run(colon_words[...])` → `forth_refresh()`。
`colon_words[28]`：0..8 为带参数词条（`w_unary`/`w_sin`/`w_acos`/
`w_log`/`w_pow10`/`w_binop`/`w_digit`/`w_lit`/`w_powroot`），9..27 为
单原语词条（各一条原语 + `p_exit`）与 `w_rndi`。

## 3. `RNDI` 作为线程码（S14，key_id 13）

```c
static __code const void (*const w_rndi[])(void) = {
    p_commit, p_swap, p_save, p_sub,
    p_one, p_add, p_rnd, p_mul, p_recall, p_add, p_int, p_exit
};
```

语义：`X ← INT(lo + (hi−lo+1)·u)`，`lo = Y`（先推）、`hi = X`（后推），
`u = RND()`。`p_save` 把 `lo` 暂存进已有的 `saved_x`（不扰动栈），
`p_recall` 把它压回栈——这正是保留 Z/T 的关键：`push_value` 每次
都以 `T ← Z` 开头，第一次 push 就会顶掉 T，故 `lo` 不能靠 push
保存在 Z/T 里，只能走 `saved_x`。推导（`push_value` 为 T←Z、Z←Y、
Y←X、X←v；二元运算后 `shift_down`：Y←Z、Z←T、T 不变）：

| 步骤 | X | Y | Z | T | 说明 |
|---|---|---|---|---|---|
| SWAP, SAVE | lo | hi | z | t | 暂存 lo |
| SUB | hi−lo | z | t | t | |
| one, ADD | hi−lo+1 | z | t | t | 宽度 |
| RND, MUL | (hi−lo+1)·u | z | t | t | 偏移 |
| RECALL, ADD | lo + 偏移 | z | t | t | |
| INT | 结果 | z | t | t | |

栈效果与本机二元运算一致：`(x', 旧 Z, 旧 T, 旧 T)`，Z/T 保留。
（HP 二元运算下沉后 T 置 0，本机 `shift_down` 不置 0，`DROP`
单独置 0——此偏差为存量行为，见 FW_VER 40 修订说明。）

线程码里 `param` 是单寄存器、词条执行中不能改，故新增三个专用小
原语：`p_add`/`p_sub`/`p_mul`（直调 `p_binop_core`，各 6 B）、
`p_one`（推 1）、`p_recall`（把 `p_save` 暂存的 `saved_x` 压入栈）。
`w_rndi` 本身 12 个 CFA = 24 B，合计新原语约 40 B——对比首版 C 实现的 805 B。

**语义变化（需接受的代价）**：

- 不做域检查：`lo > hi` 时宽度为负，结果落在 `[hi, lo]` 侧
  （仍为确定性整数）；非整数 `lo`/`hi` 直接按浮点运算；
  不再报 `E-B0`。只适合“正常输入”的组合语义。
- 浮点舍入极端情况下 `(hi−lo+1)·u` 可能恰好舍入为宽度，结果
  超出 `hi` 一格（概率 ≤ 2⁻²⁴/次）；旧 C 版有钳制，线程码版没有。

## 4. 成本

FW_VER 35（16296 B）→ FW_VER 36（16439 B），净 **+143 B**：
19 个单原语词条（76 B）+ `colon_words` 扩容（38 B）+ `w_rndi`
（26 B）+ 新原语（约 40 B）− `prims[]` 删除（36 B）+ 分发微调。
Flash 余量 969 B。行为与 FW_VER 35 除 `RNDI` 复活外不变
（主机测试原有 2376 项全部通过）。

## 5. 验证

- 主机测试 `test_forth.c`：原有 2376 项 + `RNDI` 序列
  （SEED 42 后 [1,6] 得 1,3,2,1,5,4，与 Python 参考一致）+ Y 保留。
- 模拟器：`SEED 42` 后 `1 Enter 6 Fn Fn 2` 显示 ` 1.000 00`；
  GUI Fn 页 2 第 4 行显示 `RND`/`RNDI`/`SEED`。
