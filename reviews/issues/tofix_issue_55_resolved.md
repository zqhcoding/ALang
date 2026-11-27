# tofix Issue #55: NUL 开头非空字符串真值判断不再使用 strlen

- **开发方修复**：2026-09-14
- **对应 issue**：`issue_55_nul_string_truthiness_20260913.md`（低，条件真值 × NUL 字符串）
- **状态**：tofix（待审计方验收）

## 根因

VM 真值判断对 str 使用 `strlen(c_str())`，在首个 NUL 字节截断：`"\x00"`（len=1）、
`"\x00ab"`（len=3）被判 falsy，真值结果取决于 NUL 的位置，是一种静默的、依赖取值的
分支错误。#12（8916536）已把字符串长度全链路改为携带 `strLen`/`ByteLen`（含 NUL）、
比较全字节化，真值判断是当时遗漏的一处。受影响的调用点共三处：

1. `InstJumpTrue` str 分支（vm.cc JumpTrue 家族）；
2. `InstJumpFalse` str 分支（JumpFalse 家族）；
3. 同族核对发现的 `bool()` 内置 str 分支（同样以 strlen 判真值，症状相同）。

`&&`/`||` 短路经由 JumpFalse/JumpTrue 判定（CompileBinary 的 OpId_LogicalAnd/Or
lowering），随上两处一并修复；`IsTruthy`（filter/sort/compare 等使用）本就按
`ByteLen()` 判定，无需改动。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/vm/vm.cc` | InstJumpTrue / InstJumpFalse 的 SlotString 分支改为 `GetString() != nullptr && GetString()->ByteLen() > 0`；`bool()` 内置 SlotString 分支同样改用携带字节长度（注释注明 SPEC §9.3 嵌入 NUL 合法、strlen 会误判） |

行为变化：含 NUL 的合法字符串在条件/bool()/短路判定中按真实字节长度判真值；
空串仍 falsy。`&&`/`||` 的**结果值**二态性（短路结果为布尔字面量）维持既有测试断言
不变（属阶段 3 已记录歧义，本修复不触碰）。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/control_flow/test_nul_string_truthiness.al` rc=0
   （单 NUL 串 truthy、NUL 开头串 truthy、len/comparison 前置断言全过）。
2. **正交探针**（rc=0）：中部 NUL 串 truthy；`bool()` 五态（`"\x00"`/`""`/
   `"\x00ab"`/`"ab"`）；`&&`/`||` 短路对 NUL 串的真值路由（短路结果值维持布尔
   字面量语义）；while 条件下 NUL 串判真。
3. **既有回归**：`tests/control_flow/test_condition_truthiness.al` rc=0（真值矩阵
   0/0.0/void/""/"0"/容器 TypeError 不受影响）。全量回归见 `reviews/issues/summary.md` 阶段 5 节。
