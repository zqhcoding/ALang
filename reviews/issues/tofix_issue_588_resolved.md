# tofix_issue_588 — eval 与 exec 拒绝含 NUL 字节的代码串（#588）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_588_eval_code_string_nul_truncation_20261230.md`

## SPEC 定论

代码串按 NUL 结尾读取，含 NUL 字节的代码无法完整执行。按 Python 的做法定论：代码串含 NUL 字节时抛 `ValueError`，不执行
任何部分。SPEC §15.2 的 `eval`、`exec` 条目中英文已写入该规则。

## 修复内容

`lang/c/vm/core/intrinsics.cc` 的 `eval`/`exec` 入口在调用 `EvalOrExec` 之前检查代码串是否含 `\0`，命中时抛出
`ValueError("the eval code string must not contain a NUL byte")`。

## 守卫

`tests/builtin/test_eval_code_string_nul.al`（守卫接受"完整执行"或"报错"两种结果，本修复走报错）。

## 验证记录（macOS arm64，release 构建，2026-12-30）

守卫通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/builtin/test_eval_code_string_nul.al` 在基线构建 `8bbf8df53` 判负，当前构建通过；守卫在三平台
套件运行的每一轮通过。
