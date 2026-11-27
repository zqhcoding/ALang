# tofix Issue #72: SPEC 奇数参数错误类型统一为 TypeError（文档修订）

- 修复: 2026-09-18（提交 `facde1e6`）
- 对应 issue: `issue_72_spec_dict_odd_args_20260917.md`
- 状态: resolved（2026-09-19 审计方第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与小幅数值漂移经 21a100d8 消除，A/B（两版本对照）复验通过）

## 内容

SPEC §18.6 内部有两种说法：概览表「参数数量必须为偶数，否则 `TypeError`」与
异常清单「`dict` 奇数参数：`ValueError`」。实现实测抛 TypeError（与概览
表及 §18.6 头注「类型/参数错误时抛 TypeError」一致），按 issue 建议把
异常清单该行改为 `TypeError`，消除真值标准上的自相矛盾。

改动仅 SPEC 一行；实现不改动。守卫 `tests/builtin/test_dict_ctor.al`（既
有，断言奇数参数抛错）保持通过。

## 验证记录（开发方）

- `output/bin/al --code` 探针：`dict(1)` 抛
  `TypeError: dict() requires even number of arguments (key-value pairs)`，
  与修订后 SPEC 两处一致。
- `tests/builtin/test_dict_ctor.al` PASS；SPEC 套件全量 371/371（含本节
  看护）。
