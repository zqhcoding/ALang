#202 — [vm/perf] ASAN 构建下纯 ALang 热路径退化：AnsiLexer 64KB feed ~3.5s、1MB 超 120s（ATUI ut_event 300s 预算不再够）

- **类别**：VM 执行性能（ASAN 部署构建）/ 下游测试预算
- **风险**：中（不产生错误结果，但纯 ALang 字符处理热路径的吞吐退化到原预算的数倍之外；ATUI 下游套件 ut_event.al 因此常态超时红）
- **日期**：2026-10-25
- **状态**：open（登记待查；嫌疑双向：VM 执行层或 ATUI AnsiLexer 近期改动）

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
cd ~/repo/atui
AL_MODULE_PATH=../atui/native/lib timeout 310 ~/repo/alang/output/bin/al \
  tests/ut/ut_event.al        # 300s 预算内不完成（上游注释预期 ~220s）
# 微标本：64KB ~3.5s、1MB >120s（Feed 分片 64KB，纯 ASCII 文本）
```
