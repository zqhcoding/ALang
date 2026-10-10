# tofix_issue_163 — 方法分派丢 upvalue SEGV

- **修复提交**: bebcba6a
- **根因**: 五条方法分派路径不绑定 frame upvalues，函数内定义类方法引用外层局部首次调用即 SIGSEGV
- **修复**: FindMethodClosureWithUpvalues O(1) 布局定位 + PushFrame 复位 + 空数组守卫可捕获错；连带类方法体三函数级边界（extern 泄漏修复）
- **红方验证**: 守卫 test_class_funclocal_method_freevar_call 转绿（含生成器方法复现）
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮绿 + 全量套件 + benchmark 带内（6237d280 perf 复核）
