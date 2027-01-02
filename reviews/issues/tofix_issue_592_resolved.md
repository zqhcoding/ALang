# tofix_issue_592 — filter 谓词的返回值沿用条件真值表（#592）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_592_filter_truth_table_not_condition_table_20261230.md`

## SPEC 定论

filter 谓词的返回值按条件真值表（§4.5.3）判定：容器与类实例不能作为布尔值，谓词返回这类值时抛出 `TypeError`。理由：同一个值
在语言里只能有一套真值规则，`if` 已经拒绝这类值。SPEC §9.7.20、§11.5.15、§12.3.13 中英文已写入该规则。

## 修复内容

`lang/c/vm/core/builtin/list_methods.cc`、`dict_methods.cc`、`set_methods.cc` 的 filter 实现把 `IsTruthy` 换成
`SlotConditionTruth`，不可作为布尔值的返回值抛出 `TypeError`。

## 守卫更正

`tests/list/test_container_filter_truth_parity.al` 的最后一条断言用 `==` 比较两个列表（`[1, 2, 3, 4].filter(...) == [1, 3]`）。
SPEC §4.4.1 没有规定容器之间的 `==`，实现按身份比较，两个字面量列表也不相等，所以该断言在任何 filter 行为下都成立不了。
守卫的这一条改为逐元素比较，数值真值的检查内容不变。其余三条断言未改动。

## 验证记录（macOS arm64，release 构建，2026-12-30）

守卫通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/list/test_container_filter_truth_parity.al` 在基线构建 `8bbf8df53` 判负，当前构建通过；与 #403
要求的 SPEC 条款一致。
