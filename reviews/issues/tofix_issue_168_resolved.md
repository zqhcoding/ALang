# tofix_issue_168: slab 陷阱页 cache pop 崩溃

- 修复提交: 4229ba83
- 根因: freedCount 累计计数虚增，活跃页因此被 mprotect；陷阱页节点经共享 freelist 拼入线程 cache 后，pop 时读到了只读内存
- 修复: 保护前做存在性核验（槽位全部在共享 freelist/quarantine 才保护）+ 从共享 freelist 剥离 + trap 模式禁止 cache 分发 + Free 始终执行 VerifyPtr
- 开发方验证: trap-churn .env 基线 8/8 秒崩→6/6 通过；FA soak（浸泡复现）TRAP=1 15/15
- 审计方验收（2026-10-10）: TRAP=1 trap-churn ×2 轮通过；trap 关闭路径 benchmark 在基线区间内（gc_pause 103/class_instantiate 491）
