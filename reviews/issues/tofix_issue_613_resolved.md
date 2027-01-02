# tofix_issue_613 — mutex 契约守卫把通道发送停车期间的 waiting 状态当作互斥量停车（#613）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2027-01-01 开发方立单并修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_613_co_mutex_contract_guard_park_ambiguity_20270101.md`

## 根因

守卫逐个放下等待者的到达宣告（无缓冲通道会合），并用"会合之后句柄状态为 `waiting`"确认等待者已经停在互斥量上。并行调度下，
会合唤醒可能落在发送者停车的收尾阶段而被推迟，发送者的状态在这段时间里仍是 `waiting`。主协程读到的 `waiting` 是通道发送的
停车，等待者还没有到达 `lock()`。守卫因此提前放下下一个宣告，登记顺序由调度时序决定；或者在等待者仍在途中时执行断言。

过期读取的命中率见发现单的实测表：Windows 构建主机 `AL_CO_MN=2` 下每 1000 次会合命中 7 到 12 次，macOS 默认调度下为 0。

## 修复内容

只改守卫 `tests/coroutine/test_co_mutex_atomic_contract.al`，没有改动实现。

- 等待者逐个生成：生成第 n 个等待者后，等它停在 `lock()` 上再生成下一个。等待者唯一的等待是互斥量，`waiting` 状态只可能
  是互斥量停车；三个通道与到达宣告一并移除。
- 轮询的上界从主协程 `yield` 的次数改为单调时钟的 3 秒期限，每个等待者一个期限；超时时的断言消息带上读到的状态。
- 到达顺序由生成顺序确定，不再依赖对停车状态的推断。

同族另外两个守卫（`tests/coroutine/test_co_state_pins.al`、`tests/coroutine/test_co_fault_rethrow_queued_frame.al`）也以 500 次
`yield` 为上界轮询一个新建协程的通道停车。它们等待的是协程唯一的等待，不存在状态歧义；本次没有它们判负的记录，没有改动。

## 守卫

`tests/coroutine/test_co_mutex_atomic_contract.al`。

## 验证记录（release 构建，2027-01-01）

- macOS：守卫在默认调度、`AL_CO_MN=2`、`AL_CO_MN=0`、`AL_CO_SCHED_STRESS=on AL_CO_MN=2` 四种环境下直跑都通过。
- macOS：`bash tests/run.sh --only coroutine --fresh` 主轮、单 worker 轮、强制并行轮、stress 轮各 194/194，守卫在四轮中都实际
  执行并通过。
- Linux 构建主机与 Windows 构建主机：在提交后的树上运行同一类目（Windows 用 `tests\run.ps1 -only coroutine -fresh`），
  两个平台都是主轮、单 worker 轮、强制并行轮、stress 轮各 194/194，守卫在四轮中都实际执行并通过。
- 修复前的守卫在同一台 Windows 构建主机的强制并行轮判负过一次（发现单的现场），修复后的强制并行轮通过。

## 审计方验收记录（2027-01-02）

守卫改写经审读认可：`tests/coroutine/test_co_mutex_atomic_contract.al` 逐个启动等待者以固定到达顺序，先进先出的断言没有变化。
守卫在三平台套件运行的每一轮通过，Windows x64 的压力调度轮同样通过。
