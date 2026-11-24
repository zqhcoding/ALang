# tofix_issue_215 — Windows/NTFS 挂载面测试夹具前提不成立家族（fs.chmod 平台缺口 × scandir 权限可见性）

- **状态**: tofix（测试维护移交项，红方处置落树待验收）
- **登记日期**: 2026-10-27
- **关联**: #173 家族延续；#210 三分法的夹具面（项 2 收口）

## 处置（测试维护，非解释器）

1. **`test_fs_iswritable.al`**：Windows 臂 SKIP（`sys.platform == "windows"` →
   `SKIP` + `exit(0)`，pty 家族同款约定）——测试体的 `fs.chmod` 在 Windows 是
   记录在案的平台缺口（显式抛），且断链臂依赖 `ln(1)`（Windows 不存在）；
   isWritable 语义由 POSIX 平台门禁承载。
2. **`test_fs_scandir_iterate_denied.al`**：FS 感知跳过——chmod 0 后 `WaitMode`
   回读不可见（fuseblk/NTFS 数据盘上 chmod 为 no-op）→ `SKIP` + 清理 + `exit(0)`
   替代原 `throw RuntimeError("chmod 0 never became visible")`；拒绝语义在
   chmod 生效的挂载面照常钉定。**同时收口 #210 的夹具面**（单据三分法项 1）。
3. **`test_pty_rawmode_off_on_cycle.al`**：矩阵单次 flake（R2 + solo ×3 全绿），
   按单据只观察不改；复现频率超阈值再按 #173 stress flake 处理。

## 验证

- macOS 本地：两夹具正常路径 PASS（SKIP 分支不触发）+ 缓存清理后复跑 PASS；
  三个拒绝钉测 rc=1 行为不变。
- Windows 实机（已执行）：iswritable 走 Windows SKIP 臂 rc=0；scandir_denied
  补充修复预清理 chmod 门控（平台守卫外的 try/chmod 在 Windows 抛 OSError
  未被 FileNotFoundError 捕获——修复后 fs 类别 384/384 全绿含该用例双轮）。

## 边界

- rawmode flake 若矩阵复现频率 >1/轮次批，另按 #173 处理（钉种子/降敏感度）。
