# tofix_issue_164: attrs 桶开放 upvalue 悬垂 UAF

- **修复提交**: 84ae3685
- **根因**: FindLoadedName 把模块 attrs 桶内部指针交给开放 upvalue，Rehash 后读写即 UAF（#141 写者类）
- **修复**: FindLoadedName 分级：帧 vars 源保持别名+弹帧闭合；非帧源捕获即快照 cell（Frame::captureCells 共享）
- **开发方验证**: 守卫 test_gc_upvalue_module_attrs_dangle 转绿（release+ASan 双构建）
- **审计方验收（2026-10-10）**: 守卫 ×2 轮绿 + Rehash 压力下全量套件绿
