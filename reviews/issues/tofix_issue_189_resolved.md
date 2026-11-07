# tofix_issue_189 — spawn 协程根壳完成语义（零指令重派发循环，深度定案后的专项实施）

- **状态**: tofix（红方实施落树待验收）
- **登记日期**: 2026-10-16（深挖定案）；2026-10-28 专项实施
- **关联**: 同号姊妹单（FA SLABDEAD 捕获，原独立文档已并入 issue_189 主档"附"节）已按 #191 统一释放收口定案闭环

## 深挖定案回顾（2026-10-16）

bust 帧为 spawn 协程的**根帧**（CodeModule，`instsCount=0` 设计约定）在函数帧
返回后被派发：完成判定 `frameDepth_ == 0` 对 spawn 协程永不可达（根帧恒在）→
零指令重派发循环 → frame invariant bust（复现率随机器负载 0-100%）。两轮修复
尝试（双形态豁免/零豁免）均撤销；定案方向 = 完成语义统一纳入根壳形态 +
returnModuleToCaller 审计。

## 专项实施（本批）

1. **完成判定统一**（slice.cc 新增 `CoroutineStackExhausted`）：帧栈耗尽的两种
   形态——裸深度 0，或仅剩根壳（depth 1 + CodeModule + instsCount=0）——三个
   分发循环出口点（GNUC moduleCheck / 非 GNUC moduleCheck / 外层循环顶）从裸
   `frameDepth_ == 0` 换为该判定。根壳在分发点即视为耗尽，永不进入派发——
   零指令重派发窗口从结构上消除（原流程依赖外层 recycle 兜底；根壳保留至
   切片末尾由既有 DONE 路径（b1d2051f 形态）捕获返回值）。
2. **returnModuleToCaller 审计**：recycle 路径的命名空间移交/缓存分支仅服务
   depth >= 2 的模块帧；根壳在 depth 1 触发耗尽判定时该路径不再可达——
   命名空间缓存（moduleCache_）由 Run() 预置，无行为差。
3. **切片末尾 DONE 双分支**（frameDepth_==0 与根壳形态）不变——根壳形态本就是
   b1d2051f 落树的 deadline-break 兜底，本实施让内层循环提前与其汇合。

## 测试（与实施同提交）

`tests/coroutine/test_co_root_shell_complete.al`（新守卫）：64 个立即返回
spawn 的结果/DONE 断言 + void 体 spawn 完成形态——钉定完成契约；stress
（AL_CO_SCHED_STRESS=on，4 workers）与默认模式双跑全绿；原守卫
test_co_park_swap_invariant rounds=40 维持绿。

## 验证（本地）

- 新守卫 ×2 模式 + park_swap_invariant 守卫绿（重建后复跑）。
- 聚焦 coro 套件 + 全量门禁随批次记录。
