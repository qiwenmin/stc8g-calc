# 设计 05：键位功能全部走线程码

- 状态：**已实现**（分支 `feat/thread-code`，FW_VER 41）
- **修订（FW_VER 41）**：`DROP` 删除显式置 0，`shift_down` 的 T 保留
  成为全部下沉行为的统一规则（与 HP 一致）。
- **修订（FW_VER 38）**：`w_rndi` 改用 `p_save`/`p_recall` 暂存 `lo`，
  栈效果改为与二元运算一致的 `(x', 旧 Z, 旧 T, 旧 T)`（原版会把
  Z/T 覆盖为 `lo`）；`p_3rd` 删除。
- 前置依据：`docs/design/04-random.md`（`RNDI` 首版 C 实现 805 B）、
  `src/forth.c`（现有 colon 词条与键位编码）
- **修订（FW_VER 60）**：Fn 页 2 按主题重排（设计 02 §3.3）：S2–S4 STO/RCL/⇄、
  S9–S11 SEED/RND/RNDI、S13–S16 INT/FRAC/ABS/x!，S12 与 S17–S20 预留。
  `w_clear_mem` 随 `MC` 取消而删除，`colon_words` 由 31 项减为 30 项
  （索引 9..29），其余词条下标不变；`p_recall_mem` 改为先 `p_commit` 再
  `push_value(&memory)`（HP 的 RCL 压栈语义）。
- **修订（FW_VER 56）**：Fn 页 2 重排为 S9–S11 STO/MR/MC、
  S13–S15 RND/RNDI/SEED、S17 ABS、S18 x!；S12/S16/S19/S20 预留。
- **修订（FW_VER 55）**：新增 `w_store`/`w_recall_mem`/`w_clear_mem`，
  `colon_words` 由 28 项增至 31 项，供存储器与重排后的键位使用。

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
| `KBW(word)`（`e ≥ 0xA0`） | 无参数词条：索引 `9 + (e − 0xA0)`（9..29，FW_VER 60 起），`param` 恒为 0 |

`forth_press` 统一为：查表 → `forth_run(colon_words[...])` → `forth_refresh()`。
`forth_run` 在每个 CFA 后检查 `err_flag`，输入解析非有限值时 `p_commit`
置错误并停止后续 CFA。`colon_words[30]`：0..8 为带参数词条（`w_unary`/`w_sin`/`w_acos`/
`w_log`/`w_pow10`/`w_binop`/`w_digit`/`w_lit`/`w_powroot`），9..29 为
单原语词条（各一条原语 + `NULL` CFA）与 `w_rndi`。

## 3. `RNDI` 作为线程码（Fn 页 2 S11，key_id 10；FW_VER 56 时为 S14/key_id 13）

```c
static __code const void (*const w_rndi[])(void) = {
    p_commit, p_swap, p_save, p_sub,
    p_one, p_add, p_rnd, p_mul, p_recall, p_add, p_int, NULL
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

栈效果与本机二元运算一致：`(x', 旧 Z, 旧 T, 旧 T)`，Z/T 保留
（`shift_down` 的 `Y←Z、Z←T` 且 T 不变，`DROP` 亦同）。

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
- 模拟器（FW_VER 60 现状）：`SEED 42` 后 `1 Enter 3 Fn Fn 6`（RNDI）显示 ` 2.000 00`；
  GUI Fn 页 2 第 3 行显示 `SEED`/`RND`/`RNDI`；S4 短按执行 `X↔Y`，长按关机。
