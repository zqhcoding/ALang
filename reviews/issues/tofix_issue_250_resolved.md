# tofix_issue_250: json.parse 对超出 int64 范围的整数静默钳到边界值，没有按约定降级

- **状态**: tofix（2026-11-02 修复已提交进仓库，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_250_json_int64_overflow_clamp_20261102.md`；守卫 `tests/json/test_int64_fidelity.al`（新加的边界用例组）

## 定论

超过 2^53 的整数会先经 `SubstituteBigints` 换成原始数字文本（放进 marker 载荷），
还原时 `strtoll` 没有检查 `errno == ERANGE`。于是 19 位量级、幅度越过 int64 边界
的载荷（2^63、-(2^63+1)）被静默钳到 INT64_MAX/INT64_MIN：既不是精确还原，也不是
float。ID 这类大整数被换成错误的值，而且不抛任何异常。

长度 ≥ 20 位的载荷会被 `IsInt64BeyondDouble` 的 len>19 分支当成普通数值
token 放行，走 strtod 转成 float，这条路径的行为是正确的。所以问题正好落在
19 位这个越界区间。

## 修复

`modules/json/json_adapter.cc` 的 `CjsonItemToSlot` bigint 分支：先把 `errno=0`，再调
`strtoll`；`errno == ERANGE` 时按 SPEC §12.3 降级成 `MakeFloat(strtod(...))`。
这与 2^64-1 已有的 float 降级做法一致。边界之内的行为不变：INT64_MAX/MIN、2^62
仍然是 int。

## 验证

- 守卫的边界用例组：2^63 得到 float 9223372036854775808.0，-(2^63+1) 得到 float，
  2^64-1 得到 float，INT64_MAX/MIN/2^62 仍是 int（没有回归）；
- `bash tests/run.sh --only json --fresh` 连跑两轮，13 个用例全部通过。
