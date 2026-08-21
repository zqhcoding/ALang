# ALang 蓝军测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归验收通过后重命名为 `tofix_issue_N_resolved.md` 并刷新状态。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 0 | 语法解析bug | 高 | **resolved**（2026-08-19 验收通过） | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 1 | 语法解析bug（静默错误） | 中 | **resolved**（2026-08-19 验收通过） | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |
| 2 | 虚拟机运行时bug（异常×协程） | 高 | **resolved**（2026-08-19 验收通过） | 裸 rethrow 跨协程 slice 边界丢失异常值（catch 变量变 Invalid） | 2026-08-17 | tests/exception/test_rethrow_loop.al |
| 3 | 语法解析健壮性（SEGV） | 高 | **resolved**（2026-08-19 验收通过） | 后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御） | 2026-08-17 | tests/error/test_postfix_cout_reject.al |
| 4 | 错误信息质量 | 低 | **resolved**（2026-08-19 验收通过） | `.len()` 方法调用报误导性 "unknown array method 'len'" | 2026-08-17 | tests/error/test_array_method_len_call.al |
| 5 | 字符串方法bug（v0.2回归） | 高 | **resolved**（2026-08-19 验收通过） | `str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 5 个测试 | 2026-08-17 | tests/SPEC/9_string/6_methods/4_find/test_str_find.al 等 |
| 6 | CLI 选项解析bug | 高 | **resolved**（2026-08-21 验收通过） | 短选项 `-j=disable` 未剥离前导 `=` → JIT 实际未禁用，`-r=disable`/`-b=disable` 同模式受影响 | 2026-08-19 | 见 issue_6_cli_short_option_eq_20260819.md（复现脚本内嵌） |
| 7 | JIT 正确性bug（guard side-exit） | **致命** | **resolved**（2026-08-21 验收通过） | `GUARD_CMP` 未在分支条件翻转时 side-exit → 循环内 `if` body 被永久跳过；翻转点=录制迭代时无限循环 | 2026-08-19 | tests/jit/test_guard_type_fail.al、tests/jit/test_guard_cmp_evict.al、test_guard_cmp_flip_at_record.al |
| 8 | JIT 正确性bug（x86 div/mod、runtime fallback、global typing） | 高 | **resolved**（2026-08-21 三平台验收通过，6344e9e 修复 ARM64 status 读取） | x86-64 挂起已修复；ARM64 `CALL_METHOD_RUNTIME` status 64 位读取 bug 已修复（LDR X16 → LDR W16）；三平台 33/33 JIT 全过 | 2026-08-20 | tests/jit/test_inline_threshold_exceed.al、test_runtime_method_once.al、test_runtime_global_method.al |

## 已验收（resolved）

> 报告者已于 2026-08-19 完成回归验收，全部转正。

| # | 说明 | 修复提交 | 验收结果 |
|---|------|---------|---------|
| 0 | 重构 ParseCallAndAttribute 统一字面量后缀处理（Issue 0/1 同根因） | 61548318 | `test_literal_receiver_method.al` PASS（exit=0） |
| 1 | 同上（字面量下标/切片后缀转正） | 61548318 | `test_literal_subscript.al` PASS（exit=0） |
| 2 | HeapFrame 持久化 thrownValue 跨协程 slice + GC 四路径清理 | 4fbc0b21 | `test_rethrow_loop.al` PASS（exit=0，-j 与 -j=disable）；ASan 0 泄漏 |
| 3 | ParseStdCinCout 空表达式防御（消除 SEGV） | bc94f6aa | `test_postfix_cout_reject.al` exit=1 + 明确错误，匹配 .expected |
| 4 | HandleArrayMethod 增加 len/length 属性提示分支 | e3c6c49b、9638e4fd | `test_array_method_len_call.al` exit=1 + `'len' is a property'` 提示，匹配 .expected |
| 5 | 核验 HEAD 已含正确 rfind 实现（5 个受影响测试全部 PASS） | a3d159e7（文档核验） | `test_str_find.al` PASS；naming/builtin/logging 全 PASS |
| 6 | POSIX/Windows 短选项等号参数统一剥离前导 `=` | ef34caf4 | 三平台（macOS/Linux/Windows）`-j=disable`/`-r=disable`/`-b=disable` 与长选项等价；jit-dump 确认禁用时无 trace |
| 7 | trace recorder 按录制期分支方向生成比较 guard（含 false-path 反转） | 29d4f5b1 | 三平台 7 个 guard 测试全 PASS（含蓝军新增 M=1000 录制期翻转守卫）；注释 `startPc_` 已修正 |
| 8 | x86 div/mod 寄存器保护、runtime fallback inlineSkipDepth、global typing、ARM64 status 32-bit LDR | e3433a21, 6344e9e | 三平台 33/33 JIT 全过；ARM64 3 个之前失败测试全部恢复（test_runtime_method_once=1500, test_jit_oop_basic=1125750, test_jit_oop_multi_call=4500）；benchmark 正确性全过 |

## 验收说明

- 完整测试套件（`tests/run.sh --single`）：主套件 408/409、SPEC 298/298、单元测试 46/46。
- 唯一失败为 mem_suite 的 4 个 FAIL_LEAK（exception_churn / gc_upvalue_cycle / exception_rethrow / deep_return_forest）——经 **ASan 验证 0 泄漏错误**，判定为 macOS VmRSS 监控误判（内存峰值后未释放回 OS），非真实回归；与 CLAUDE.md「VmRSS 监控为 Linux 专属，macOS 不可靠」一致。
- mem_suite 其余 24 项 PASS，Cache 套件全 PASS。
