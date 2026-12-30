# 560 — [上游批次/中] verification-runtime 批次的 cli 守卫与 UT 在 Windows 判负（三守卫 × 3 模式轮 + 2 UT）

- **分类**: 上游批次回归（verification runtime / CLI 事件与治理通道，Windows 面）
- **风险**: 中（Windows 全量套件余留 6 项判负全部归属本批次；macOS 对应类目全绿——与
  #556/#559 同根的平台验证缺口，构建已由 #556 修复，本单覆盖运行期判负面）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机，变基前的 a1f39fd91 树全量验证轮，TESTS_RC=1）

`a1f39fd91` 是变基前的提交，变基后对应 `eebc04960`。失败清单（"Failed tests (across rounds)"
块）：

| 测试 | 判负轮 |
|---|---|
| `tests/cli/test_cli_capability_scan_schema.al` | main / Single-Worker / Forced-Parallel |
| `tests/cli/test_cli_tmp_cache_roots.al` | main / Single-Worker / Forced-Parallel |
| `tests/cli/test_cli_policy_effective_event.al` | main / Single-Worker / Forced-Parallel |
| UT `verification_clock` | main |
| UT `embedder_policy` | main |

另两项与本案分立：`gc/mem_suite` 判负 = #510（open）；`http/test_http_post_streaming_stale_wake_reuse.al`
仅 Stress 轮判负（模式翻转，非确定性，待复现归因）。

同批测试在 macOS 本机全绿（批次作者的验证基线亦记录 macOS 全绿）。失败现场的具体断言
输出在验证轮日志的对应测试段，修复时先取。

## 复现命令（Windows 主机）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1 -fresh
# 或聚焦：
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1 -only cli -fresh
```

## 2026-12-24 复验与修复（Windows 主机，树 `8b577d2a6` 全量验证轮）

- 三个 cli 守卫（capability_scan_schema、tmp_cache_roots、policy_effective_event）在三个模式轮
  全部通过。它们所依赖的重定向写法已由上游按平台改写（提交 `eeecfd6d7`、`c80102207`）。
- 两个 UT 的判负原因是构建失败，不是断言失败：
  `tests/ut/embedder_policy/test_embedder_policy.cc` 第 18 行与
  `tests/ut/verification_clock/test_verification_clock.cc` 第 24 行报
  `fatal error C1083: 无法打开包括文件: "sys/wait.h"`。该轮 34 个 UT 构建中只有这两个失败。
- 两个 UT 以 `fork()` 驱动宿主场景，属于 POSIX-only；上游的平台验证记录也把它们列为仅
  macOS 与 Linux 覆盖。但 `tests/run.ps1` 在 Windows 上只跳过 `raw_mode` 与 `gc_cycle_embed`，
  所以每个 Windows 全量轮都有两项固定判负。

修复：`tests/run.ps1` 在 Windows 上把 `embedder_policy` 与 `verification_clock` 列入
POSIX-only 跳过清单，写法与既有的两个跳过项相同。

## 关联

- #556（同批次 Windows/Linux 构建断裂，已修复 tofix）、#559（同批次 Linux 两守卫确定性
  挂死，已修复 tofix）——三单合观为该批次"macOS 绿、Linux/Windows 断"的平台验证缺口全貌。
- `gc/mem_suite` 判负归 #510；Forced-Parallel 轮的翻转守卫另见 #561。
