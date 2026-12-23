# 560 — [上游批次/中] verification-runtime 批次的 cli 守卫与 UT 在 Windows 判负（三守卫 × 3 模式轮 + 2 UT）

- **分类**: 上游批次回归（verification runtime / CLI 事件与治理通道，Windows 面）
- **风险**: 中（Windows 全量套件余留 6 项判负全部归属本批次；macOS 对应类目全绿——与
  #556/#559 同根的平台验证缺口，构建已由 #556 修复，本单覆盖运行期判负面）
- **日期**: 2026-12-23
- **状态**: open（取证立案；未修复）

## 现象（实测，Windows 主机，a1f39fd91 树全量验证轮，TESTS_RC=1）

失败清单（"Failed tests (across rounds)" 块）：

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

## 关联

- #556（同批次 Windows/Linux 构建断裂，已修复 tofix）、#559（同批次 Linux 两守卫确定性
  挂死，open）——三单合观为该批次"macOS 绿、Linux/Windows 断"的平台验证缺口全貌。
- 开发方向：批次作者以 Windows 实机日志逐守卫定位（事件通道在 Windows 的命名管道路径、
  tmp/cache 根解析、capability-scan schema 输出差异为候选面）。
