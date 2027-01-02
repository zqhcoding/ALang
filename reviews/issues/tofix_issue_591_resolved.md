# tofix_issue_591 — str.slice 与下标切片拒绝非整数边界（#591）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_591_slice_non_int_bounds_silent_20261230.md`

## 根因

`str.slice`（`lang/c/vm/core/builtin/string_methods.cc`）与 `InstLoadSlice`（`lang/c/vm/core/ops/attr.cc`）对非整数槽按
"未提供"处理；`list.slice` 已严格校验。

## 修复内容

- `str.slice`：给出的 start、end、step 不是 int 时抛出 `TypeError`（与 `list.slice` 相同的消息形式）。
- `InstLoadSlice`：取栈后统一校验三个边界槽，只接受 int 或省略时的 void 占位，其余抛出 `TypeError`，一次覆盖字符串、列表与
  字节串三条臂。
- SPEC §9.7.16 与 §10.7 中英文写入"边界必须是 int 或省略，其他类型抛 `TypeError`"。

## 守卫

`tests/string/test_string_slice_non_int_reject.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

守卫通过；JIT 开启与 `-j=disable` 下结果一致。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/string/test_string_slice_non_int_reject.al` 在基线构建 `8bbf8df53` 判负，当前构建通过。补充探针：
布尔与浮点边界抛出 `TypeError`；`int64` 装箱值作为边界按数值比较，越界方向与未装箱的值一致。
