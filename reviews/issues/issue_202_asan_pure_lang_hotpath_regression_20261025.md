#202 — [vm/perf] ASAN 构建下纯 ALang 热路径退化：AnsiLexer 64KB feed ~3.5s、1MB 超 120s（ATUI ut_event 300s 预算不再够）

- **类别**：VM 执行性能（ASAN 部署构建）/ 下游测试预算
- **风险**：中（不产生错误结果，但纯 ALang 字符处理热路径的吞吐退化到原预算的数倍之外；ATUI 下游套件 ut_event.al 因此常态超时红）
- **日期**：2026-10-25
- **状态**: resolved（2026-11-07 蓝军验收通过：哈希集合面以 release 代理判据复核（111k 岛 mark 85ms，修复前 2.3s）+ 本轮 mem_suite release 29/29 无超线性；ASan 权威臂与下游 ut_event 300s 判据为平台受限面，按 2026-11-07 蓝军裁定以代码审阅验收）


## 观测行为（实测）

ATUI 下游 `tests/ut/ut_event.al`（60s 默认预算）在当前 HEAD 常态超时。上游
run.sh 已为该套件单独给 300s 预算（注释：ASAN forensics 使 event 层套件
~220s 对 ~2s 真实工作），当前仍超。微标本（仅 import AnsiLexer，stdlib 其余）：

| 输入 | 耗时 |
|---|---|
| 64KB 逐 64KB Feed | ~3551ms |
| 1MB 同分片 | >120s（未完成） |
| 4MB | 未测（1MB 已超） |

1MB ≈ 16 × 64KB，线性外推应 ~57s，实测 >120s —— 超线性，非纯 ASAN 常数减速。
标本文本为纯 ASCII（无转义序列），事件数 = 字节数（每字节一事件）。

## 影响

- ATUI ut_event.al（含 10MB TestLexPerfSmoke）在 300s 预算下常态超时，套件
  80/81；下游无法以全量绿作为回归基线。
- 任何 ASAN 构建下逐字符解析热路径的下游功能同理受害。

## 根因方向

双向嫌疑：(a) alang VM 近期提交（native wait points、USR2 诊断）在解释执行
或 ASAN 交互上的减速；(b) ATUI AnsiLexer 近期改动（Meta 前缀 Ctrl+Alt 解码）
引入的每字节病态。标本为纯 ASCII 无 ESC 序列，(b) 的解码分支不应触发——
偏向 (a)，但需在非 ASAN 构建下复测排除 ASAN×新代码交互。

## 复现命令

```
cd <ATUI checkout>
AL_MODULE_PATH=<ATUI checkout>/native/lib timeout 310 <alang checkout>/output/bin/al \
  tests/ut/ut_event.al        # 300s 预算内不完成（上游注释预期 ~220s）
# 微标本：64KB ~3.5s、1MB >120s（Feed 分片 64KB，纯 ASCII 文本）
```

## 蓝军审计定案（2026-10-25/26，三臂 A/B + 零构建甄别）

嫌疑方向 (a) **坐实**：VM 环收集器默认化（`8008807b`）为根因，与 #206 同域。

AnsiLexer Feed 微标本（纯 ASCII 64KB 分片，`AL_MICRO_CHUNKS` 环境变量化；标本落盘
于蓝军 worktree 的 micro202.al 探针（未落树））：

| 臂 | 64KB | 256KB | 1MB | 规模律 |
|---|---|---|---|---|
| release HEAD | 169ms | ~870ms | 3480ms | 线性 |
| ASan HEAD 默认（cycle） | 3611ms | 31595ms | **193651ms**（#206 修复后仍同） | **超线性** |
| ASan HEAD `AL_GC_CYCLE=0` | 1824ms | 7698ms | 31260ms | 线性 |
| ASan `264f8c21`（10-22，mark-sweep 默认） | 1630ms | 7081ms | — | 线性 |
| ASan `2ed7bf0f`（10-23 bisect） | 1760ms | — | — | — |

结论链：
1. 回归窗口 bisect 至 `8008807b`（默认翻转）：翻转前（`2ed7bf0f`）与翻转后
   `AL_GC_CYCLE=0` 同速线性——**元凶 = 环收集器模式本身**，非 wait points/USR2/
   forensics（#206 修复不影响本面，已实测排除候选累积因果）。
2. 超线性机制：lex 循环每字节产一事件、整 chunk 的 65536 事件在 Feed 末一次性
   死亡 → 单个收集轮出现 island≈processed≈65536 的巨岛 → `CycleRound` 的
   `isSnapshot`/`inIsland` 嵌套线性成员扫描（gc_cycle.cc:297-309/355-368）为
   O(island×processed)，ASan 插桩放大约 20×（#206 单内已建议改哈希集合）。
3. 常数项 2×：环模式每对象簿记（newborn 注册/首引用 ticket/候选捕获的互斥量）
   在 ASan 下的放大。

**修复方向（红方）**：`CycleRound` 的 `isSnapshot`/`inIsland` 成员判定改哈希集合
（与 #206 的旗标修复同提交）；可选：候选快照分批裁定。修复判据：ASan 下
`AL_MICRO_CHUNKS=16` 回到线性（≤ ~60s），`ut_event.al` 300s 预算内完成。
