# tofix_issue_152: 二元链编译期递归爆栈

- **修复提交**: 09c74167
- **根因**: 左结合二元链编译期递归无上限（16000 项加链 SIGSEGV）
- **修复**: AL_COMPILE_DEPTH 表达式遍历限深（CallExprHandler RAII，默认 1000，可用 env 调整）；eval/exec 的编译失败改为抛出可捕获的 RuntimeError
- **开发方验证**: 守卫 test_binop_chain_eval_crash 转绿；SPEC §24.7 同步
- **审计方验收（2026-10-10）**: 守卫 ×2 轮绿 + 全量套件绿；此前状态行仍写 open，未同步更新
