# tofix_issue_250 — json.parse 对超 int64 整数静默钳位而非按约定降级

- **状态**: tofix（2026-11-02 修复落树，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_250_json_int64_overflow_clamp_20261102.md`；守卫 `tests/json/test_int64_fidelity.al`（边界组新增）

## 定案

超过 2^53 的整数经 `SubstituteBigints` 换为原始数字文本（marker 载荷），
恢复时 `strtoll` 未检查 `errno == ERANGE`：19 位量级、幅度越过 int64 边界
的载荷（2^63、-(2^63+1)）被静默钳位为 INT64_MAX/INT64_MIN——既非精确还原
也非 float，ID 类大整数被替换为错误值且无任何异常。

（≥ 20 位的载荷被 `IsInt64BeyondDouble` 的 len>19 分支放行为普通数值
token，走 strtod → float，行为正确；故缺口恰在 19 位越界区间。）

## 修复

`modules/json/json_adapter.cc` `CjsonItemToSlot` bigint 分支：`errno=0` 后
`strtoll`，`errno == ERANGE` 时按 SPEC §12.3 降级 `MakeFloat(strtod(...))`——
与 2^64-1 的既有 float 降级一致；边界内行为不变（INT64_MAX/MIN、2^62 仍
int）。

## 验证

- 守卫边界组：2^63 → float 9223372036854775808.0、-(2^63+1) → float、
  2^64-1 → float、INT64_MAX/MIN/2^62 → int（不回归）；
- `bash tests/run.sh --only json --fresh` 双轮 13 用例全绿。
