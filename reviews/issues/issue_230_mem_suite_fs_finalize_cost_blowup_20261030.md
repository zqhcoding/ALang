# Issue #230 — [gc/mem_suite] fs_finalize 用例成本爆炸（macOS 39+ CPU 分钟不终止 vs 基线秒级；w2 6× 放大）

- **分类**: 测试基建（mem_suite 判定形态 × GC 成本交互）/ 跨平台
- **风险**: **中高**（套件 mem_suite 段被单用例阻塞——全量门禁从 ~2 分钟 mem_suite 变为 40 分钟+不终止，门禁时效性失效；非内存正确性面）
- **日期**: 2026-10-30（蓝军本机复验发现）
- **状态**: open（红方立案待修复）
- **关联**: `48db1f6c`（泄漏判定改产线循环收集器形态——本批）/ `3eb556fd`（round-end live envelope 判定）/ `67cc4b4d`（cycle round 补 drain）/ `f05b3fec`（trapped 页释放）/ #176（fs_finalize 语料本体）/ #220（判据域）

## 观测行为（实测，macOS arm64，HEAD `d6c5d56c`，Release）

```
[fs_finalize] running ...   # 39+ CPU 分钟 100% 单核未终止（蓝军外科终止）
# 昨日基线（bece1a11 + 06122eb8 同机）：mem_suite 全套 ~119s 含 fs_finalize 秒级
# w2 run 3（同批）：mem_suite 716s（全套 6× 放大，但能完成）
# ub gate4：mem_suite 75s 完成（Linux 正常）
```

用例预算：`mem_fs_finalize.al` 双层 while（100000×100000 上界）——上界内但
macOS 实测执行成本爆炸；平台分叉（mac 爆炸 / w2 6× / ub 正常）指向
**finalize churn × 循环收集器/新 drain 路径的成本放大**，非死循环。

## 根因方向

1. `48db1f6c` 将用例改跑产线循环收集器（原 FULL 硬编码移除）——fs 句柄
   finalize churn 触发每轮全堆 drain（`67cc4b4d` 双路 DrainDeferredFrees）
   的成本随 churn 频度放大；
2. 或 trapped 页 mprotect 往返（`f05b3fec`）在 fs churn 形态下的系统调用
   成本（macOS mach trap 系）。

## 修复方向

- 用例预算降档（迭代数按平台/形态缩放）或 case 级超时（runner 加预算）；
- 定位 f05b3fec/67cc4b4d 在该形态的热点（perf record）后收窄 drain 触发面。

## 复现命令

```
bash tests/gc/mem_suite/run.sh    # macOS HEAD d6c5d56c：fs_finalize 段 >39 分钟
```
