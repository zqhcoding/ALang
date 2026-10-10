# tofix_issue_168 — slab 陷阱页 cache pop 崩溃

- **修复提交**: 4229ba83
- **根因**: freedCount 累计计数虚增致活跃页被 mprotect，陷阱页节点经共享 freelist 拼入线程 cache 后 pop 只读内存
- **修复**: 保护前存在性核验（槽位全在共享 freelist/quarantine）+ 共享 freelist 剥离 + trap 模式禁 cache 分发 + Free 恒 VerifyPtr
- **红方验证**: trap-churn .env 基线 8/8 秒崩→6/6 绿；FA soak TRAP=1 15/15
- **蓝军验收（2026-10-10）**: TRAP=1 trap-churn ×2 轮绿 + trap 关闭路径 benchmark 带内（gc_pause 103/class_instantiate 491）
