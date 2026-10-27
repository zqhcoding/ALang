# 215 — [测试可移植性] Windows/NTFS 挂载面上测试夹具前提不成立家族（fs.chmod 平台缺口 × scandir 权限可见性）

- **类别**：测试夹具可移植性（#173 家族延续）
- **风险**：低-中（非解释器缺陷；Windows 全量门禁恒定假红，掩盖真回归的可见性）
- **日期**：2026-10-27
- **状态**：open（蓝军 w2 全量矩阵甄别；测试维护移交项）

## 实测甄别（w2 i7-1260P，HEAD bece1a11 + 可移植补丁）

| 测试 | 现象 | 甄别 |
|---|---|---|
| `fs/test_fs_iswritable.al` | R1+R2 FAIL：`OSError: chmod is not supported on Windows`（test 自身第 12 行 `fs.chmod(TMP, 0o444)` 平台显式抛出） | **测试体调用 Windows 不支持的 API**——需 Windows skip 分支（与 raw_mode 的 POSIX-only SKIP 对称） |
| `fs/test_fs_scandir_iterate_denied.al` | R1+R2 FAIL（自防 "chmod 0 never became visible" 超时） | **NTFS 权限位前提不成立**——与 Linux 侧 fuseblk(NTFS) 数据盘同根因（探针：fuseblk chmod 0 无效/ext4 生效）；单据 #210 三分法已定案环境性 |
| `pty/test_pty_rawmode_off_on_cycle.al` | 仅 R1 FAIL（R2 单 worker 轮 PASS + 蓝军 solo ×3 全绿，AL_TEST_BIN 置位后） | **调度相关单次 flake**——矩阵自报"Inconsistent verdicts across rounds"，建议常态重跑确认后维持观察（#173 stress flake 同族） |

## 修复方向（测试维护，非解释器）

1. `test_fs_iswritable.al`：Windows 臂 SKIP（fs.chmod 平台缺口是记录在案行为）。
2. `test_fs_scandir_iterate_denied.al`：FS 感知跳过——chmod 后 stat 回读模式不变
   即 SKIP 并注记（fuseblk/NTFS 通吃，Linux 数据盘 + Windows 双面消除）。
3. `test_pty_rawmode_off_on_cycle.al`：矩阵重跑观察；若复现频率 >1/轮次批，按
   #173 stress flake 处理（钉种子/降敏感度）。

## 复现

```powershell
# <checkout>（Windows host）：
output\bin\al.exe tests\fs\test_fs_iswritable.al        # OSError: chmod is not supported on Windows
output\bin\al.exe tests\fs\test_fs_scandir_iterate_denied.al   # "chmod 0 never became visible" 超时
```
