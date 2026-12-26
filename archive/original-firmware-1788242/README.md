# 原固件备份（冻结快照）

这是重写固件之前，对原固件实现源码的**冻结备份**，仅供参考，
不得在此目录内修改；新实现应写在仓库其他位置（如新的 `src/`）。

## 来源

- 源提交：`17882420a1af2a5d0e19cfc1ff095e02f660a8d7`（`main`）
- 提交信息：feat: 增加Fn长按显示高精度数值功能并改进显示精度控制
- 提交日期：2025-04-26T20:40:15+08:00
- 备份时工作区状态：源码内容与上述提交**逐字节一致**，仅存在
  文件权限（mode 644→755）的差异，故备份内容等价于该提交的源码树。
- 同步的 git 标签：`original-firmware`（指向同一提交，可用
  `git show original-firmware:src/main.c` 查看）。

## 内容

| 路径 | 说明 |
|---|---|
| `src/` | 全部固件源码：`main.c/io.c/uart.c/util.c/tinymath.c` 及对应头文件、`compat.h` |
| `include/stc15.h` | STC15 系列 SFR 头文件（原固件给 STC8G1K17 使用） |
| `boards/stc8g1k17.json` | PlatformIO 板级定义 |
| `platformio.ini` | 构建/下载配置 |
| `README.original.md` | 原仓库 README（键盘布局说明，已知与 `prog_map` 不一致） |
| `build/` | 上一次成功构建产物 `firmware.hex/.map/.mem`（2025-04-26 构建） |
| `docs/HARDWARE.md` | 备份时的硬件反推文档快照（见仓库 `docs/` 的最新版与电路图 `docs/schematic.jpg`） |
| `MANIFEST.sha256` | 本目录全部文件的 SHA-256 清单，可用 `sha256sum -c MANIFEST.sha256` 校验 |

## 未包含

`.git/`、`.pio/`（除 `build/` 三个产物外）、`.vscode/`、`.env`、
`.pi/`、`diff.tmp`（已忽略的临时 diff 文件）。

## 恢复参考

```sh
# 查看某文件
cat archive/original-firmware-1788242/src/io.c

# 校验备份完整性
cd archive/original-firmware-1788242 && sha256sum -c MANIFEST.sha256

# 从 git 标签恢复到工作区（谨慎，会覆盖文件）
git checkout original-firmware -- src include boards platformio.ini
```
