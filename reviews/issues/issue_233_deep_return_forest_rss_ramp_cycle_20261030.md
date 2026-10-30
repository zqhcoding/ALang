# Issue #233 — [gc/mem_suite] deep_return_forest 深返回森林 RSS 持续爬升不收敛（cycle 收集器默认形态）

- **分类**: 运行时（GC × cycle 收集器 × 深返回帧森林 churn）——缺陷
- **风险**: **中**（mem_suite 1/29 FAIL_LEAK，全量门禁红；RSS 以 ~150-220kB/sample 线性爬升全程不收敛，~300MB 未释放；非崩溃面，生产长跑存在慢性 RSS 上升风险）
- **日期**: 2026-10-30
- **状态**: **open**
- **关联**: #230（同日 FULL 模式 sweep grace 滞留——已修复）、`67cc4b4d`（cycle round drain）、`f05b3fec`（trapped 页释放）、10-24 entry（native-iterator churn 泄漏族）

## 观测行为（实测，macOS arm64，Release，monitor RSS 斜率判定）

```
用例: tests/gc/mem_suite/src/mem_gc_deep_return_forest.al（AL_GC_THRESHOLD=5000，2ms 采样，240s 预算）
HEAD（优化批次后）:  FAIL_LEAK  221.96 -> 163.5 kB/sample（~307MB 未释放）
同树批次前二进制:    FAIL_LEAK  188.42 -> 144.8 kB/sample（~294MB 未释放）
全量套件（同日）:     mem_suite 28/29，唯一失败即本用例；其余 28 用例全 PASS
```

签名：RSS 锯齿峰值整体单调抬升，采样斜率全程为正不收敛。用例形态为深返回
帧森林 churn（大量嵌套调用的帧对象反复构建/丢弃，AL_GC_THRESHOLD=5000
低阈值高频触发 barrier 轮次）。

## 与性能优化批次的无关性（同日 A/B 已排除）

同窗口用批次前二进制（当前 HEAD 减去当日 4 个 perf 提交）复跑同用例：
FAIL_LEAK 签名一致（斜率与未释放量同量级）。泄漏由 10-26 之后、本批次
之前的 master 提交引入——嫌疑面：`67cc4b4d`（cycle round 补 drain）、
`f05b3fec`（trapped 页释放）、`449a71ef`（quarantine 溢出回收）、
`b28d3d7d`（direct-root census 裁定锚定）、10-30 的 #230 修复族
（grace 位域收窄 + keep 印记改位）。10-26 的记录（"mem_suite 29/29"）
是该用例最后已知 PASS 点。

## 根因方向

1. 深返回帧的 HeapFrame/帧栈释放路径在 cycle 模式下滞留：帧对象经
   DeferDataChildRelease/DeferFree 的延迟释放链，若 drain 面漏掉某一
   帧形态（如嵌套 wait-drive assist 帧），其 pin 单位悬置 → rc 钉住 →
   每轮 live 爬升；
2. candidate-pin floor 的存活判定与帧 forest 的共享子结构（frame vars
   指向同一容器）交互：floor CAS 失败路径反复重入候选缓冲，每轮重复
   计数但从不裁定；
3. newborn 注册表对"出生即被帧持有的帧对象"的 prune 裁定与
   kNewbornPruneThreshold 低阈值（用例强制 5000）交互放大。

## 复现命令

```
cd <checkout>
AL_GC_THRESHOLD=5000 output/bin/al tests/gc/mem_suite/mem_monitor.al \
  --label deep_return_forest --interval 0.002 --budget 240 \
  --output /tmp/drf.json -- \
  output/bin/al tests/gc/mem_suite/src/mem_gc_deep_return_forest.al
# 期望 PASS；当前 FAIL_LEAK（RSS 斜率不收敛）
```

## 附注

- 邻接调查会话（另一 checkout）当日已在深挖本用例（长时间高 RSS 运行），
  本工单提供批次前后 A/B 归因，避免与性能批次混淆。
- 修复后验证：本用例 PASS + mem_suite 29/29 + 全量套件绿。
