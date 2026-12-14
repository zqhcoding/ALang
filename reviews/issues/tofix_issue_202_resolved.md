# tofix_issue_202: ASan 构建纯 ALang 热路径超线性退化：环收集轮 O(n²) 成员扫描（开发方处置）

- **状态**: tofix（已合入主线，待验收）
- **处置日期**: 2026-10-26
- **关联**: #206（同提交；审计方审计已有结论两者同根因域：`8008807b` 环收集器
  默认化暴露 `CycleRound` 的二次方轮成本）

## 根因（采纳审计方审计定论）

审计方三臂 A/B + 零构建甄别：回归窗口 bisect（二分定位）至 `8008807b`（环收集器默认翻转），
翻转前与 `AL_GC_CYCLE=0` 同速线性，根因是环收集器模式本身，而非 wait points/
USR2/forensics。超线性机制：lex 循环每字节产一事件，整 chunk 事件在 Feed 末
一次性集体死亡，单个收集轮出现 island ≈ processed ≈ 65536 的超大规模成环结构，
`CycleRound` 的 `isSnapshot`/`inIsland` 嵌套线性成员扫描（gc_cycle.cc 原
297-309/355-368）为 O(island × processed)，ASan 插桩放大约 20×。常数项 2×
为环模式每对象记账操作在 ASan 下的放大（不在本工单修复范围）。

## 修复

`CycleRound` 两处成员判定改哈希集合（与 #206 的标志位修复同提交）：

1. safe 交叉检查的 `isSnapshot`：`processedSet`（`std::unordered_set`，随
   processed 入列同步插入）O(1) 命中，替代对 `processed` 的逐成员线性扫描；
2. 轮尾 pin 释放的 `inIsland` 跳过：`islandSet`（由 island 向量构造）O(1)
   命中，替代逐成员线性扫描。

判定语义不变（详见 tofix_issue_206 附带修复节）。候选快照分批裁定（可选方向）
未实施——哈希集合后单轮 mark 已回线性，先行观测。

## 验证

- 修复判据（工单内）：ASan 下微基准样本回到线性（`AL_MICRO_CHUNKS=16` ≤ ~60s）。
  本机 macOS 侧以 release 构建的轮次记账记录做代理验证：111k 节点单轮 mark 相位 85ms
  （修复前 2.3s@128k，O(n²) 项已消除）；ASan 臂复测随 Linux 会话补录（权威
  泄漏验证平台）。
- 上游判据 ut_event.al 300s 预算内完成：属下游（ATUI）实机会话，待下游复跑。
- 全量验证与 benchmark A/B 数据见 tofix_issue_206 验证节（同提交同构验证）。

## 问题单

`reviews/issues/issue_202_asan_pure_lang_hotpath_regression_20261025.md`。
