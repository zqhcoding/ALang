# Issue 480: [原生模块/中] 套接字关闭、超时与协程唤醒路径上的数据竞争

- **分类**: 原生模块（socket 适配层）/ 语言运行时（原生停靠的唤醒登记）
- **风险**: 中。三处竞争都在修复之前的代码上存在，目前只在 ThreadSanitizer 构建下看到报告。涉及的字段是套接字上下文里的状态和协程原生停靠登记项。读写不加同步时，读侧可能按过期状态继续收发或关闭句柄。
- **日期**: 2026-12-13
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_480_resolved.md`）。原状态记录：open

## 现象（实测）

ThreadSanitizer 构建，在修复之前的代码上运行下面两个测试时出现报告。当前工作树的 ThreadSanitizer 套件运行中，这两个测试在默认轮、强制并行轮和压力调度轮同样失败，单 worker 轮通过。

**1. 唤醒登记项尚未构造完成就被读取**（`tests/coroutine/test_co_socket_close_dispatch_race.al`，每次 4 条报告，其中两条是这个形状）：

```
Read of size 8 by thread T2 (mutexes: write M0):
    #0 lang::vm::VM::WakeCorosParkedOn(void*)
    #1 lang::vm::VM::ApiCoroUnblockByContext(LangModuleApi*, void*)

Previous write of size 8 by thread T8:
    #0 lang::vm::CoroNativeContextEntry::CoroNativeContextEntry()
    #1 lang::vm::CoroNativeContextEntry::CoroNativeContextEntry()

Location is heap block allocated by:
    #1 lang::vm::VM::ApiCoroBlockWithAbandon(LangModuleApi*, void*, ...)
```

**2. 超时回调与接收调用读写同一个套接字上下文字段**（同一测试）：

```
Write of size 4 by main thread:
    #0 OnSocketTimeout(void*, int, unsigned int) socket_adapter.cc:417
    #1 lang::DispatchFiringTimers(lang::EventLoop*)

Previous read of size 4 by thread T4:
    #0 SocketTcpRecv(LangModuleApi*, LangSlot*, int) socket_adapter.cc:1091
```

**3. 关闭与接收并发访问同一个套接字**（`tests/coroutine/test_co_socket_close_wake_race.al`）：

```
Read of size 4 by thread T8:
    #0 SocketTcpRecv(LangModuleApi*, LangSlot*, int) socket_adapter.cc:932

Previous write of size 4 by thread T14:
    #0 SocketTcpClose(LangModuleApi*, LangSlot*, int) socket_adapter.cc:1312
```

## 影响

协程停靠在套接字接收上，另一个协程或超时定时器同时关闭这个套接字时进入这些路径。网络服务里关闭连接与接收并发是常见情形。

## 根因方向

第 1 处：`ApiCoroBlockWithAbandon` 为停靠的协程创建登记项并登记到按上下文唤醒的链表上。唤醒方持有互斥锁读取登记项，创建方在锁外写入登记项的字段。需要确认登记项是在构造完成之后才挂入链表，还是挂入与字段写入之间没有同步。修法是先完成构造，再在同一把锁下挂入链表。

第 2 处和第 3 处：`socket_adapter.cc` 中的套接字上下文由事件循环线程（定时器回调）和 worker 线程（接收、关闭调用）共同访问，被竞争的字段没有用原子操作或锁保护。两个测试的程序本身也是在两个协程里不加同步地关闭和接收同一个套接字，属于 SPEC §14.5 定义的不安全访问；但适配层在关闭之后不应继续按过期的状态访问句柄。可以先把这些状态字段改成原子变量，再评估是否在上下文上加一把锁。

## 复现

用 ThreadSanitizer 构建（`bash build.sh -T`），在 `<checkout>` 下运行，多运行几次：

```sh
<checkout>/output/bin/al <checkout>/tests/coroutine/test_co_socket_close_dispatch_race.al
<checkout>/output/bin/al <checkout>/tests/coroutine/test_co_socket_close_wake_race.al
```

出现报告时退出码为 139，标准错误里有 `WARNING: ThreadSanitizer: data race`，调用栈如上。
