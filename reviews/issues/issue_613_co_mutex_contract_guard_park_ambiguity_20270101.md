# issue_613: mutex 契约守卫把通道发送停车期间的 waiting 状态当作互斥量停车，到达顺序的固定在并行调度下不成立

- **类别**: 测试守卫 / 协程（`tests/coroutine/test_co_mutex_atomic_contract.al` 的 FIFO 到达顺序固定）
- **风险**: 低（守卫自身的竞态。在 Windows 构建主机的强制并行轮偶发判负，一个模式轮因此被判定为失败；被测的互斥量唤醒顺序没有发现问题）
- **日期**: 2027-01-01
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2027-01-01 开发方立单并修复，待审计方验收）

## 现象

Windows 构建主机上 `tests\run.ps1 -only coroutine -fresh` 的强制并行轮里，`tests/coroutine/test_co_mutex_atomic_contract.al`
判负一次。同一轮的主轮、单 worker 轮与 stress 轮都是 194/194，强制并行轮 193/194。断言现场在
`tests/.run_state/failures_r3.txt`：

```
tests/coroutine/test_co_mutex_atomic_contract.al:76:8: AssertionError: all waiters parked
    assert(w1.state == "waiting" && w2.state == "waiting" && w3.state == "waiting", "all waiters parked")
```

## 复现测试用例

`tests/coroutine/test_co_mutex_atomic_contract.al`（修复后的守卫）。修复前的守卫在隔离直跑时不判负，只在并行调度与
CPU 争用下低概率判负，没有确定性的复现命令。同一场景的探针在 Windows 构建主机上的运行记录：

| 环境 | 运行 | 结果 |
|---|---|---|
| `AL_CO_MN=2`（与强制并行轮相同的环境），无争用 | 修复前的守卫 300 次 | 0 次判负 |
| `AL_CO_MN=2`，4 个忙循环 | 修复前的守卫 600 次 | 1 次判负 |
| `AL_CO_MN=2`，8 个忙循环 | 同场景探针 2400 次 | `all waiters parked` 对应的检查点 0 次不匹配；1 次（第 290 次）在三个句柄都是 `waiting` 的情况下 `FIFO wake order` 断言判负，解锁后的唤醒顺序不是 1、2、3 |

## 根因

守卫用"会合之后句柄状态为 `waiting`"推断"等待者已经在互斥量上登记"。这个推断在并行调度下不成立。

通道会合唤醒发送者时（`lang/c/vm/core/sync/channel.cc` 的 recv 会合分支调用 `CoroUnblock`），如果发送者正处在自己停车的
收尾阶段（`lang/c/vm/core/coro/park.cc` 的 `CoroBlock` 发布 `CORO_WAITING` 之后、切片收尾的冲刷之前），`CoroUnblock` 把唤醒
推迟给收尾冲刷，发送者的状态在这段时间里保持 `waiting`。主协程这时读到的 `waiting` 是通道发送的停车，不是互斥量的停车。

实测这个窗口（探针：先等一个发送者在无缓冲通道上停车，随即完成会合并立刻重读发送者的状态；发送者的 `send` 返回后向
一个列表追加元素，以此区分两种停车）：

| 主机 | 环境 | 每 1000 次会合的命中次数 |
|---|---|---|
| Windows 构建主机 | `AL_CO_MN=2`，无争用 | 9、12、7（三轮） |
| Windows 构建主机 | `AL_CO_MN=2`，8 个忙循环 | 0、3、4（三轮） |
| macOS | 默认调度 | 0 |
| macOS | `AL_CO_MN=2` | 4；另一次 200 次会合命中 1 次 |
| macOS | `AL_CO_MN=2`，8 个忙循环 | 0 |

守卫受这个窗口影响的两种后果：

1. 主协程读到过期的 `waiting`，立即放下一个等待者的到达宣告。下一个等待者可能先在互斥量上登记，登记顺序由调度时序
   决定，解锁后的唤醒顺序随之不再是 1、2、3。这是第 290 次探针运行的 `FIFO wake order` 判负。
2. 断言执行时，某个等待者仍在从会合走向互斥量停车的途中，状态是 `ready` 或 `running`，`all waiters parked` 判负。这是套件
   强制并行轮的判负形态；那次运行的句柄状态没有记录，按同一机制解释。

轮询以主协程 `yield` 的次数为预算（500、1000、1500），同族守卫多用 500000 到 2000000。8 个忙循环下探针的自旋计数最大
到 248，预算余量不大；本次记录的两次判负都不是预算耗尽造成的（第 290 次运行三个句柄都是 `waiting`）。

被测的互斥量没有缺陷：`MutexTransferOwnership` 在互斥量自身的锁内把所有权交给队首等待者，登记顺序确定时唤醒顺序随登记
顺序。状态读取的时效性 SPEC §14.2.7 没有约定，推迟唤醒是停车收尾握手的一部分，不作为实现缺陷立单。

## 影响

守卫在 Windows 的强制并行轮低概率判负，把整个模式轮判定为失败，与 #561 收集的单次翻转同族。下游代码如果用同样的
"会合后读 waiting"方式确认一个协程已停在某个同步原语上，会得到同样的错误推断。

## 修复内容

守卫改为逐个生成等待者：生成第 n 个等待者后，等它停在 `lock()` 上再生成下一个。等待者唯一的等待就是互斥量，它的
`waiting` 状态只可能是互斥量停车，不再需要通道宣告。轮询改为以单调时钟为上界（每个等待者 3 秒），不再依赖主协程 `yield`
的次数。到达顺序由生成顺序确定。

## 验收标准

`tests/coroutine/test_co_mutex_atomic_contract.al` 通过；`tests/coroutine` 类目各模式轮通过。
