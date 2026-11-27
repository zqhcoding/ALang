# tofix_issue_156: AugAssign 非法目标被静默丢弃

- **修复提交**: 0ffac0b5
- **根因**: CompileAugAssign 目标白名单缺 else 拒绝分支，1 += 2 与 f() += 1 编译运行双成功、结果静默丢弃
- **修复**: 白名单链尾补上 else 拒绝分支，报 invalid augmented-assignment target 并带位置的编译错误
- **开发方验证**: 守卫 test_augassign_invalid_target_silent 转绿；SPEC §4.6.2 同步
- **审计方验收（2026-10-10）**: 守卫 ×2 轮 + 白名单边界探针（嵌套下标/属性/call 属性全通过）
