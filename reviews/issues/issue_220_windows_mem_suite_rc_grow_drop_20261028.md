# 220 — [gc mem_suite/Windows] rc_grow_drop 在 w2 判 FAIL_LEAK：引用增长样本未在预算内稳定（平台差异面）

- **类别**: GC mem_suite / Windows（判定环境差异或回归，边界未定）
- **风险**: 中（Windows mem_suite 门禁阻断项；Linux/macOS 权威门禁全绿）
- **日期**: 2026-10-28
- **状态**: open（红方立案；边界 A/B 未做，待 Windows mem 专项）

## 观测行为（实测，w2，树含 2026-10-27/28 GC 批次）

```
FAIL_LEAK (Memory growing steadily: 1058.18 -> 700.53kB/sample (not stabilizing, 181735kB not released), samples=170)
  - rc_grow_drop: FAIL_LEAK
```

- 判定文案自相矛盾处：引用样本 1058 → 700 是**下降**趋势，却报"growing
  steadily"——斜率判定窗口/基线的取数面需核查（#143 判据面同域）。
- 历史边界：#203 蓝军 w2 复核（2026-10-27）记录 mem_suite 29/29 全 PASS——
  rc_grow_drop 在本批之前于 w2 通过。本批 GC 变更（#206 幸存者旗标 / #204 批量
  裁定 / #213 探针注记 + marked 原子化 / #189 完成语义）均经 Linux/macOS
  mem_suite 全绿；Windows 专属触发面未知。

## 首要诊断（下一个专项的第一步）

w2 上 pre-batch 树（c50078f1）与本批 HEAD 的 rc_grow_drop A/B（构建 + 单例跑），
切分"平台环境漂移 / 本批回归 / #143 判据对 Windows 样本的适应面"。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
tests\gc\mem_suite\run.ps1     # rc_grow_drop FAIL_LEAK（其余用例含 fs_finalize 面）
```
