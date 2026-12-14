# tofix Issue #70: not/! 与条件共用同一真值表（字符串不再被拒）

- **修复**: 2026-09-18（提交 `8fde977a`）
- **对应 issue**: `issue_70_not_truthiness_divergence_20260917.md`
- **状态**: resolved（2026-09-19 审计方第二轮验收通过；首轮的阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B（两版本对照）复验通过）

## 根因与修复

真值判定原先有三套互不一致的口径：`bool(x)` 全类型支持；条件上下文
（InstJumpTrue/False）支持 str/bytes/type/exception/native-class/ptr；
`not`（InstUnaryNot）只支持 bool/void/int/float。`s=""` 时 `if s` 走 falsy 分支，
而 `not s` 直接抛 TypeError，与 §4.5.3「not 为逻辑非且与条件语义同源」矛盾。

修复：将 InstJumpFalse 的真值表提取为 vm.h 内联共享辅助
`VM::SlotConditionTruth`（bool/void/int/float/str/bytes/type/exception/
native-class/ptr 十类可用；str/bytes 按携带字节长判定，NUL 开头的非空串
仍为 truthy；容器在三种上下文一致拒绝），由 `InstJumpTrue`/`InstJumpFalse`/
`InstUnaryNot` 三个站点共同驱动。`not x` 即「x 的条件真值」取反；容器
`not` 保持 TypeError（与条件契约一致，见阶段 5 的锁定测试）；bool() 真值
（空容器 falsy）不动——A5 容器真值统一性仍为 spec-ambiguous，待决策。

## 验证记录（开发方）

- 守卫 `tests/operators/test_not_truthiness.al` 转正（not ""==true、
  not "a"==false、not "0"==false、bool/int/float 一致）。
- 探针：`if not s` 双分支、容器 not 抛 TypeError（与条件同拒）、
  `&&`/`||` 短路不受影响、not void==true、not 0.0==true。
- `test_chain_and_logic_pinned.al`、`test_condition_truthiness.al`、
  `test_nul_string_truthiness.al`（§4.5.4 短路 + NUL 真值契约）无回归。
- SPEC §4.5.3 补一句真值域声明（与条件上下文一致 + 容器一致拒绝）。
