#202 — [vm/perf] ASAN 构建下纯 ALang 热路径退化：AnsiLexer 64KB feed ~3.5s、1MB 超 120s（ATUI ut_event 300s 预算不再够）

- **类别**：VM 执行性能（ASAN 部署构建）/ 下游测试预算
- **风险**：中（不产生错误结果，但纯 ALang 字符处理热路径的吞吐退化到原预算的数倍之外；ATUI 下游套件 ut_event.al 因此常态因超时而失败）
- **日期**：2026-10-25
- **状态**: resolved（2026-11-07 审计方验收通过：哈希集合改动在 release 构建下以代理判据复核（111k 对象成环结构 mark 85ms，修复前 2.3s），本轮 mem_suite release 29/29 无超线性增长；ASan 权威臂与下游 ut_event 300s 判据在本平台无法复测，按 2026-11-07 审计方裁定以代码审阅验收）


## 观测行为（实测）

ATUI 下游 `tests/ut/ut_event.al`（60s 默认预算）在当前 HEAD 常态超时。上游
run.sh 已为该套件单独给 300s 预算（注释原文：ASAN forensics 使 event 层套件
~220s 对 ~2s 真实工作），当前仍然超时。微基准样本（仅 import AnsiLexer，stdlib 其余）：

| 输入 | 耗时 |
|---|---|
| 64KB 逐 64KB Feed | ~3551ms |
| 1MB 同分片 | >120s（未完成） |
| 4MB | 未测（1MB 已超） |

1MB ≈ 16 × 64KB，线性外推应 ~57s，实测 >120s，呈超线性增长，不是纯 ASAN 的常数倍减速。
样本内容为纯 ASCII（无转义序列），事件数 = 字节数（每字节一事件）。

## 影响

- ATUI ut_event.al（含 10MB TestLexPerfSmoke）在 300s 预算下常态超时，套件
  80/81；下游无法再以全部用例通过作为回归基线。
- 任何 ASAN 构建下逐字符解析热路径的下游功能同样受影响。

## 根因方向

双向嫌疑：(a) alang VM 近期提交（native wait points、USR2 诊断）在解释执行
或 ASAN 交互上的减速；(b) ATUI AnsiLexer 近期改动（Meta 前缀 Ctrl+Alt 解码）
引入的每字节病态开销。样本为纯 ASCII 无 ESC 序列，(b) 的解码分支不应触发，
因此偏向 (a)；但需在非 ASAN 构建下复测，以排除 ASAN 与新代码的交互。

## 复现命令

```
cd <ATUI checkout>
AL_MODULE_PATH=<ATUI checkout>/native/lib timeout 310 <alang checkout>/output/bin/al \
  tests/ut/ut_event.al        # 300s 预算内不完成（上游注释预期 ~220s）
# 微标本：64KB ~3.5s、1MB >120s（Feed 分片 64KB，纯 ASCII 文本）
```

## 审计方审计定论（2026-10-25/26，三臂 A/B + 零构建甄别）

嫌疑方向 (a) **坐实**：VM 环收集器默认化（`8008807b`）为根因，与 #206 同域。

AnsiLexer Feed 微基准样本（纯 ASCII 64KB 分片，分片大小经 `AL_MICRO_CHUNKS` 环境变量配置；
探针 micro202.al 写在审计方 worktree 中，未提交进仓库）：

| 构建 | 64KB | 256KB | 1MB | 耗时随规模的增长规律 |
|---|---|---|---|---|
| release HEAD | 169ms | ~870ms | 3480ms | 线性 |
| ASan HEAD 默认（cycle） | 3611ms | 31595ms | **193651ms**（#206 修复后仍然相同） | **超线性** |
| ASan HEAD `AL_GC_CYCLE=0` | 1824ms | 7698ms | 31260ms | 线性 |
| ASan `264f8c21`（10-22，mark-sweep 默认） | 1630ms | 7081ms | — | 线性 |
| ASan `2ed7bf0f`（10-23 bisect） | 1760ms | — | — | — |

结论链：
1. 回归窗口 bisect（二分定位）至 `8008807b`（默认翻转）：翻转前（`2ed7bf0f`）与翻转后
   `AL_GC_CYCLE=0` 同速且均为线性，**根因就是环收集器模式本身**，而非 wait points、USR2 或
   forensics；#206 的修复不影响本工单，候选累积这一因果假设已实测排除。
2. 超线性机制：lex 循环每字节产一事件，整 chunk 的 65536 个事件在 Feed 末尾一次性
   集体变为垃圾，单个回收轮因此出现 island≈processed≈65536 的超大规模成环结构，
   `CycleRound` 的 `isSnapshot`/`inIsland` 嵌套线性成员扫描（gc_cycle.cc:297-309/355-368）为
   O(island×processed)，ASan 插桩又放大约 20×（#206 工单内已建议改哈希集合）。
3. 常数项 2×：环模式每对象的记账操作（newborn 注册、首引用 ticket、候选捕获的互斥量）
   在 ASan 下的放大。

**修复方向（开发方）**：`CycleRound` 的 `isSnapshot`/`inIsland` 成员判定改哈希集合
（与 #206 的标志位修复同一提交）；可选：候选快照分批裁定。修复判据：ASan 下
`AL_MICRO_CHUNKS=16` 回到线性（≤ ~60s），`ut_event.al` 300s 预算内完成。
