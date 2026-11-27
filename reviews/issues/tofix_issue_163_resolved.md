# tofix_issue_163: 方法分派丢 upvalue SEGV

- **修复提交**: bebcba6a
- **根因**: 五条方法分派路径不绑定 frame upvalues，函数内定义的类方法引用外层局部变量时，首次调用即 SIGSEGV
- **修复**: FindMethodClosureWithUpvalues 做 O(1) 布局定位，PushFrame 复位，加空数组守卫后该错误可被捕获；连带修复类方法体的三处函数级边界（extern 泄漏）
- **开发方验证**: 守卫 test_class_funclocal_method_freevar_call 转为通过（含生成器方法复现）
- **审计方验收（2026-10-10）**: 守卫跑 2 轮通过 + 全量套件通过 + benchmark 在基线区间内（6237d280 perf 复核）
