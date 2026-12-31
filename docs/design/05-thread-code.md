# 设计 05：键位功能全部走线程码

- 状态：**已实现**（分支 `feat/thread-code`，FW_VER 36）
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
    p_commit, p_enter, p_rnd, p_swap, p_3rd, p_sub,
    p_one, p_add, p_swap, p_mul, p_add, p_int, p_exit
};
```

语义：`X ← INT(lo + (hi−lo+1)·u)`，`lo = Y`（先推）、`hi = X`（后推），
`u = RND()`。推导（`push_value` 为 T←Z、Z←Y、Y←X、X←v）：

| 步骤 | X | Y | Z | 说明 |
|---|---|---|---|---|
| COMMIT, Enter | hi | hi | lo | 复制 hi |
| RND | u | hi | lo | 生成 u |
| SWAP, 3RD | lo | hi | u | 把 lo 取回 X |
| SUB, one, ADD | hi−lo+1 | u | lo | 宽度 |
| SWAP, MUL | (hi−lo+1)·u | lo | — | 偏移 |
| ADD, INT | INT(lo + …) | lo | — | 结果，Y 保留为 lo |

线程码里 `param` 是单寄存器、词条执行中不能改，故新增三个专用小
原语：`p_add`/`p_sub`/`p_mul`（直调 `p_binop_core`，各 6 B）、
`p_one`（推 1）、`p_3rd`（推 Z，栈旋转辅助）。`w_rndi` 本身 13 个
CFA = 26 B，合计新原语约 40 B——对比首版 C 实现的 805 B。

**语义变化（需接受的代价）**：

- 不做域检查：`lo > hi` 时宽度为负，结果落在 `[hi, lo]` 侧
  （仍为确定性整数）；非整数 `lo`/`hi` 直接按浮点运算；
  不再报 `E-B0`。只适合“正常输入”的组合语义。
- `Y` 保留为 `lo`（旧 C 版 `shift_down`，Y 变为旧 Z）。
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
