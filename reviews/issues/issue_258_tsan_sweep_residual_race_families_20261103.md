#258 — [vm/并发·中高] TSan 全类目扫描残留竞争族（A/B 确证先于本批）：upvalue 关闭/读取、JIT LoopTick 计数器、跨 worker 共享对象 attr 路径

## 分类

- 类别：VM 并发（数据竞争三族，相互独立）
- 风险：中高（每族单独为中；合为单跟踪，因为三者同批发现、按同一套排查协议确认、修复互不阻塞）
- 日期：2026-11-03
- **状态**: resolved（2026-11-07 审计方验收通过：族 B jit tick 原子化 + 族 A upvalue 关闭状态机守卫（anonymous_forms/introspection/platform_console/shared_object_race/timer_closure_capture）全绿；TSan 权威验证环境属于平台受限项，按 2026-11-07 审计方裁定以代码审阅验收；族 C SPEC §14.5 定论在树）


## 发现途径

同 #257：TSan 协议 coroutine 全类目扫描（174 项 ×4 轮），17 个失败用例逐个直跑甄别，其中 0 份在套件日志可见（runner 不回收 stderr），直跑后全部实锤为真竞争报告（部分纯 TSan 慢化预算超时的用例已剔除，见文末清单）。对其中 5 个代表用例做基线 A/B（worktree TSan 构建）。

## 族 A：upvalue 生命周期（关闭/读取并发）— 先于本批

- 竞争双方：主线程 `CloseUpvaluesForFrame`（`InstLoadLocalReturn` 路径，写 upvalue open/close 标志 size 1 与值槽 size 8）× worker `InstLoadUpvalue`（读同址）+ `Slot::Tag()` 读。
- 触发：协程取消/返回引发帧关闭时，M:N worker 上的另一协程仍持有并读取该 open upvalue。
- 复现：`test_co_anonymous_forms.al`（3/3 rc=139，2-3 报告）、`test_co_timer_closure_capture.al`（rc=139，2 报告）。**基线同现**（anonymous_forms 2/2 rc=139）。
- 方向：upvalue 关闭需与 worker 读侧同步（关闭站自旋等待/代际票据/或关闭走全局互斥）；与 #163/#164（upvalue UAF，已闭）同域，但属于并发维度的新形态。

## 族 B：JIT LoopTick 计数器 write/write — 先于本批

- 竞争双方：两个 M:N worker 同时执行 `LangJitLoopTick`（size 8 write/write，同址）。
- 复现：`test_co_introspection.al`（rc=139，1 报告）。**基线同现**。
- 方向：back-edge/loop-tick 计数改 relaxed atomic（`fetch_add(1, relaxed)`）或 per-executor 计数聚合；注意该计数器若参与阈值判定需明确非原子读的容忍策略。

## 族 C：跨 worker 共享对象 attr 路径 — 先于本批（语义层面待决策）

- 竞争双方：`InstLoadAttr` × `InstLoadLocalStoreAttrImm`（同实例 attr 槽 read/write 跨 worker 并发）。
- 复现：`test_co_shared_object_race.al`（rc=139，2 报告；该测试本身即共享对象竞争压力形态）。**基线同现**。
- 待决策：语言层是否承诺「不同 worker 上的协程并发读写同一对象安全」——若不承诺（文档化 M:N 共享需用户侧同步），本族降级为文档缺口；若承诺，则 attr 路径需要每对象锁/无锁协议。建议开发方与 SPEC 侧联合定论后拆单。

## 非竞争的 TSan 失败（甄别为慢化预算超时，不入本单）

`test_co_safepoint_wait_point_storm/survives`、`test_co_park_registry_dedup`、`test_co_preempt_signal_storm`、`test_co_socket_close_dispatch_race`、`test_co_cancel_*_window_race`、`test_co_waitgroup_misuse`、`test_co_mn_exit_with_busy_coro`、`test_co_wait_chain_native_stack`（单 worker 轮）——直跑未捕获 ThreadSanitizer 报告或为超时/看门狗形态（TSan 5-10× 慢化 + 107s 级用例超预算）；与 #231 同型（计时余量）。

## 复现命令

```bash
# TSan 构建；逐个直跑（套件 runner 不回收 stderr，勿以套件日志判零报告）
cd tests/coroutine
TSAN_OPTIONS=halt_on_error=0 timeout 300 <al>/output/bin/al test_co_anonymous_forms.al        # 族 A
TSAN_OPTIONS=halt_on_error=0 timeout 300 <al>/output/bin/al test_co_introspection.al          # 族 B
TSAN_OPTIONS=halt_on_error=0 timeout 300 <al>/output/bin/al test_co_shared_object_race.al     # 族 C
```

## 证据文件

`/tmp/af_1..3.log`、`/tmp/ts_*.log`、`/tmp/base_*.log`（基线 A/B）——机器临时文件，决定性栈帧已摘录进本单。
