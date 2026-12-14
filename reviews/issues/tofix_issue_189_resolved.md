# tofix_issue_189: spawn 协程只剩根帧时的完成语义（消除零指令重派发循环，深度定论后的专项实施）

- **状态**: tofix（开发方实施已提交，等待验收）
- **登记日期**: 2026-10-16（深挖定论）；2026-10-28 专项实施
- **关联**: 同号姊妹单（FA SLABDEAD 捕获，原独立文档已并入 issue_189 主档"附"节）已按 #191 的统一释放方案定论并完成

## 深挖定论回顾（2026-10-16）

出问题的帧是 spawn 协程的根帧（CodeModule，按设计约定 `instsCount=0`），它在函数帧
返回之后被派发。完成判定 `frameDepth_ == 0` 对 spawn 协程永远不可达，因为根帧一直在栈上，
于是形成零指令重派发循环，并报 frame invariant bust（复现率随机器负载在 0-100% 之间波动）。
两轮修复尝试（双形态豁免、零豁免）都被撤销。定论方向是把完成语义统一覆盖只剩根帧的形态，
并对 returnModuleToCaller 做审计。

## 专项实施（本批）

1. 完成判定统一（slice.cc 新增 `CoroutineStackExhausted`）：帧栈耗尽有两种形态，一种是深度
   为 0，另一种是只剩根壳（depth 1、CodeModule、instsCount=0）。三个分发循环的出口点
   （GNUC moduleCheck、非 GNUC moduleCheck、外层循环顶）都从裸 `frameDepth_ == 0` 换成这个
   判定。根壳在分发点就被视为耗尽，不再进入派发，因此零指令重派发的窗口在结构上被消除。
   原来的流程依赖外层 recycle 做保底处理；根壳保留到切片末尾，由既有的 DONE 路径
   （b1d2051f 的形态）捕获返回值。
2. returnModuleToCaller 审计：recycle 路径中的命名空间移交与缓存分支只服务于 depth >= 2 的
   模块帧。根壳在 depth 1 就触发耗尽判定，这条分支不再可达。命名空间缓存（moduleCache_）
   由 Run() 预置，没有行为差异。
3. 切片末尾 DONE 的两个分支（frameDepth_==0 与根壳形态）保持不变。根壳形态本来就是
   b1d2051f 提交的 deadline-break 保底处理，本次实施让内层循环提前与它会合。

## 测试（与实施同提交）

`tests/coroutine/test_co_root_shell_complete.al` 是新增守卫：64 个立即返回的 spawn 做结果
与 DONE 断言，另加函数体无返回值的 spawn 完成形态，用来固定完成语义的契约。
stress 模式（AL_CO_SCHED_STRESS=on，4 workers）与默认模式各跑一遍全部通过；
原有守卫 test_co_park_swap_invariant 在 rounds=40 下维持通过。

## 验证（本地）

- 新守卫在 2 种模式下通过，park_swap_invariant 守卫也通过（重建之后复跑）。
- 聚焦 coro 套件与全量验证的结果随批次记录。
