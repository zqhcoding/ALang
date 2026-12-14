# Issue #231: [测试基建/低-中] string 下标线性扫描计时天花板在模式轮负载下欠稳（test_string_subscript_scan 跨轮抖动）

- **分类**: 测试基建（计时天花板 × 模式轮负载）/ 上游 perf 批次的验收事项
- **风险**: **低-中**（测试自身为计时判定：200k 码点混合 ASCII/UTF-8 扫描，ASan 下标称 ~7s，天花板须"clear every supported build multiplier"。在全量验证的 mode 轮（单 worker/压力轮）负载窗口内两次先失败，重试后一次 PASS 一次 FAIL。判定对机器负载敏感，全量验证被单点抖动阻断）
- **日期**: 2026-10-30
- **状态**: resolved（2026-10-30 开发方按方向 (b) 完成实施：8 段等分扫描 + 段速率比值判定（max/min < 8）。负载尖峰对全部段等比放大，而二次方回归呈 ~15x 段增长，因此判定对负载免疫；60s 总长 backstop 拦住真正的 hang；正确性断言（检查点读值+码点计数）原样保留）

## 观测行为（实测，全量验证 4 轮）

| 轮 | 判定 |
|---|---|
| 主轮（ALang Test Suite） | 先失败后重试 PASS（`Running: ... (retry after failure) ✓ PASS`） |
| 单 worker 轮 | 先失败后重试 FAIL（跨轮不一致，验证 exit 1 的两个来源之一） |
| 直跑 ×3（清 .alc） | 3/3 PASS（exit 0） |

同验证 stress 轮另有一例 `test_co_wait_chain_native_stack.al` 失败（stress
env 直跑 PASS），属于 wait-chain native 栈既有 open 家族（issue_185 系），
不在本单范围。

## 根因方向

`6fa9fd5c`（下标锚点缓存，O(n²)→O(n)）+ `195cae5b`（线性天花板测试）：
天花板按构建倍率设定，但未给模式轮的调度与校验插桩负载（AL_CO_SCHED_STRESS、
AL_MARK_VERIFY、单 worker 串行化）留足余量；ASan 载荷 ~7s 在天花板中占比过高，
负载窗内越线。方向：(a) 提高天花板余量或按负载档位缩放；(b) 改为
分段速率断言（比较相邻分段耗时而非绝对墙钟）；(c) 模式轮跳过计时判定
（与 `--no-mem` 思路相同的 `SKIP (timing-sensitive)` 开关）。

## 复现命令

```bash
# 直跑（清缓存）应稳定 PASS：
rm -rf tests/string/.alc
timeout 120 output/bin/al tests/string/test_string_subscript_scan.al
# 验证复现：全量 tests/run.sh --fresh，观察 string 类在主轮/单 worker 轮
# 的 (retry after failure) 轨迹（本批次实测：主轮 retry PASS、单 worker retry FAIL）
```

## 2026-10-30 开发方处置（方向 b 实施完成，resolved）

判定从绝对墙钟天花板改为分段速率比值：扫描分 8 段等分（每段 25k 码点），
断言 `max(segMs)/min(segMs) < 8`。

- 对负载免疫：模式轮的调度、校验插桩、同机负载对全部段等比放大，比值不变；
- 判读能力保留：二次方回归的段成本随位置线性增长（8 段首末比 ~15x）。8x 阈值
  上方留 ~2x 抖动余量，下方距回归签名 ~2x，两侧都有判读区间；
- 60s 总长 backstop 拦住真正的 hang（ASan 标称 ~7s，8x 余量）；
- 值断言（s[i] 检查点 + sumLen 计数）原样保留，计时改动不影响正确性。

验证：直跑 PASS（清缓存）、验证 `--test string/test_string_subscript_scan.al` PASS。
