# 220: [gc mem_suite/Windows] rc_grow_drop 在 Windows 主机判 FAIL_LEAK：引用增长样本未在预算内稳定（疑似平台判定差异）

- 类别: GC mem_suite / Windows（判定环境差异或回归，边界未定）
- 风险: 中（Windows mem_suite 验证阻断项；Linux/macOS 权威验证全部通过）
- 日期: 2026-10-28
- 状态: resolved（2026-12-21 开发方对齐台账：残余形态由 #227、#229 承接，两者均已 resolved）。原状态记录：open（开发方登记。2026-10-28 续测补充：同日第二轮 mem_suite 中 rc_grow_drop 并未复现，转为 `exception_rethrow`/`deep_return_forest` 两用例 FAIL_LEAK，且其判定引文同样是下降样本（284.5→277.3、811.3→435.3 kB/sample）。失败用例轮间漂移，加上判定引文与文案矛盾，坐实了首要嫌疑：判据对 Windows 样本的适配问题（#143 判据域）。真泄漏可能性降级；边界 A/B（两个版本对照复跑）仍待专项首步）

## 观测行为（实测，Windows 主机，树含 2026-10-27/28 GC 批次）

```
FAIL_LEAK (Memory growing steadily: 1058.18 -> 700.53kB/sample (not stabilizing, 181735kB not released), samples=170)
  - rc_grow_drop: FAIL_LEAK
```

- 判定文案自相矛盾处：引用样本 1058 → 700 是下降趋势，却报"growing
  steadily"。斜率判定的窗口与基线取数方式需要核查（与 #143 判据同域）。
- 历史边界：#203 审计方 Windows 主机复核（2026-10-27）记录 mem_suite 29/29 全部
  PASS——rc_grow_drop 在本批之前于 Windows 主机通过。本批 GC 变更（#206 幸存者
  标志位 / #204 批量裁定 / #213 探针注记 + marked 原子化 / #189 完成语义）均经
  Linux/macOS mem_suite 全绿；Windows 特有的触发条件未知。

## 首要诊断（下一个专项的第一步）

Windows 主机上 pre-batch 树（c50078f1）与本批 HEAD 的 rc_grow_drop A/B（构建 + 单例跑），
切分"平台环境漂移 / 本批回归 / #143 判据对 Windows 样本的适配问题"。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
tests\gc\mem_suite\run.ps1     # rc_grow_drop FAIL_LEAK（其余用例含 fs_finalize 面）
```

## 追加（2026-10-29 审计方三平台验收）：真增长形态复现，真泄漏嫌疑回升

本会话三次独立 FAIL_LEAK，样本均为持续增长，不是"下降样本误读"：

- macOS solo 轮2：`string_join` early=103456kB late=163686kB（continuous growth，samples=2035）；
  轮1、轮3 及套件内全部通过——间歇性。
- Ubuntu 主机 gate2 主轮 + 单 worker 轮：`deep_return_forest`（tail slope 28.9kB/sample，
  +35212kB over final 1426 samples，"unbounded growth released only by process death"）
  + `string_join`（120892→203964kB，samples=3992）双用例双轮。
- Windows 主机两轮矩阵 mem_suite 均 FAIL（exit 713/716），详情见套件日志。

#203 定论的 string_join 在其关闭时用的精确用例上间歇复归。开发方 GC 批次
（#206 幸存者标志位 / #204 批量反边闭包 / 根枚举重构）后嫌疑回升。建议开发方
把"判据 A/B"升级为"真泄漏追猎"（churn（反复创建并丢弃对象）形状 × AL_GC_CYCLE
双态 × ASan QUARANTINE（释放后隔离期）对照）。判定维持 open 且升真泄漏嫌疑。
