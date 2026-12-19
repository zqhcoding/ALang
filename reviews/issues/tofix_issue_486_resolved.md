# tofix_issue_486_resolved — eval 追加路径符号合并与操作数重映射整体移入追加锁临界区

- **对应缺陷单**: `reviews/issues/issue_486_eval_reload_tsan_definefunc_operand_20261216.md`
- **验收**: 2026-12-19 审计方验收通过，转 resolved

## 根因与修复（开发方 2026-12-17）

eval 追加路径的发布块在释放 codesAppendMutex_ 之后才做符号合并与操作数重映射，第 4 步循环上界在锁外重读 codes_.size()，并发写入方落在窗口内时范围被拉长到别人的新鲜代码段，把已重映射过的 DefineFunc/CallDirect 操作数再加一次本条 eval 的 baseIdx（实测 5→8，基址对账吻合）。修复：第 3/4 步整体移入追加锁临界区，锁序不变。

## 验收记录（审计方，macOS arm64 TSan 构建）

- `tests/module/test_module_eval_reload_code_append.al`（eval+reload 组合守卫）在 TSan 构建、`AL_CO_MN=2` 下 4/4 通过，零报告（修复前约 50% SIGSEGV）。
- `tests/module/test_module_concurrent_import.al`、`tests/basic/test_eval_complex.al` 各 4/4 通过。

## 结论

TSan 维度通过，守卫全绿，转 resolved。
