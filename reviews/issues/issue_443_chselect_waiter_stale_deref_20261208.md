# Issue #443: [coroutine·高] channelSelect 的 waiter 条目陈旧解引用：M:N 并发 erase 后读已失效 entry（ASan container-overflow / 换容器即 heap-use-after-free）

- **分类**: 协程（channel select 的 waiter 生命周期 + M:N 调度交互）
- **风险**: 高（channelSelect 确定性 ASan 中止，coroutine 类回归门被阻塞；串行功能语义经 `detect_container_overflow=0` 验证无损）
- **日期**: 2026-12-08
- **状态**: resolved（2026-12-08 会话内修复并验证：真实缺陷点为 resolveDeadlineCases 发送分支的 erase 后读 `it->consumed`——迭代器失效解引用，非跨线程条目票据问题；修复后测试 5/5 绿、coroutine 聚焦双轮 185/185，门禁恢复。开放期落的两处加固（claim 协议 + scan-break-rescan）保留）

## 现象

`tests/coroutine/test_channel_select_fifo_deadline.al` 在当前 ASan 构建下 3/3 确定性中止（5c21dbd79 与 e65fd7dea 同样复现——pre-existing，非近期 JIT 批次引入）：

1. **deque 容器（现役）**：ASan `container-overflow`，fault 于 `IntrinsicChannelSelect::$_1`（teardownState，内联 ChannelSelectDeregisterAll）内 sendWaiters 迭代解引用 `consumed`（+0x10）——libc++ 新版对 deque 也做容器注解，读落在块的注解范围外，但块本身存活；
2. **换 std::list 试验**：同一 fault 点变为 `heap-use-after-free`（同线程 alloc/free/读，free 栈 = `list::erase` from `$_1+0x4c4`，fault 栈 = `$_1+0x534`）——erase 释放节点后紧邻的解引用再次命中该节点；
3. **`ASAN_OPTIONS=detect_container_overflow=0`**：deque 构建功能全绿（PASS，exit 0）——无其他内存错误，缺陷收敛为「陈旧条目解引用」：某路径持有 waiter entry 的指针/迭代器，跨过另一执行流的 erase 后继续读（deque 下读到存活块的陈旧字节——伪良性；list 下即真 UAF）。

## 复现

```sh
<checkout>/output/bin/al tests/coroutine/test_channel_select_fifo_deadline.al   # 3/3 中止
ASAN_OPTIONS=detect_container_overflow=0 <checkout>/output/bin/al tests/coroutine/test_channel_select_fifo_deadline.al   # 功能全绿
```

## 已排除 / 已核实的线索

- 锁纪律逐一核实：sendWaiters/recvWaiters 的全部 push/erase/元素变异站点均持 data->mu（含 scan、performRecv、注册窗口、detach、deregister）——纯锁缺失未找到；
- prune abandoned 判定无关（gc 侧零证据）；JIT 无关（`--jit=disable` 同崩溃）；与 b8cf0b5a4/db81ead6c（本会话 JIT 批次）及上游 cd49a6c72/6bd4b59b0（字符串 tag 修复）均无交集（e65fd7dea 与 5c21dbd79 双基线复现）；
- 反汇编定界：fault 读 = sendWaiters 迭代 `operator* +0x10`（consumed，Slot 8 字节布局），free = 同 loop `list::erase`；$_1 范围 21KB（teardownState 内联 deregister），条件短路序（hf → consumed → closedWake）被编译器重排（closedWake 先读、body 提前），erase 后对 [迭代器槽] 的再解引用确凿；
- **嫌疑集中**：M:N 下 waiter entry 的指针/迭代器跨线程 erase 后失效——`takeSendEntry` 形态的裸指针跨 park/恢复窗口、或 scan/handoff 与 teardown 的条目释放窗口；claim 协议（本票已落）封堵了 kill-vs-re-register 双解除对 registrations 的竞态，但 waiter 条目级窗口仍在。

## 影响

coroutine 类回归门被本测试阻塞（ASan 构建必崩）；串行功能经禁用注解验证无损失。等待条目生命周期修复后恢复门禁。

## 修复方向

1. 以「条目所有权票据」替换裸指针/迭代器跨窗口持有：waiter entry 增加 generation 票据，所有跨 park/CoroUnblock 的 entry 访问经票据重验；
2. 或把 `takeSendEntry`/scan/handoff 的 entry 指针全部改为「索引 + 重验」或复制的 Slot 值，CoroUnblock 前快照全部待读字段（value/hf/consumed）；
3. 修复后以本测试 + channel 聚焦回归（双轮含 stress）验证；`detect_container_overflow=0` 只作诊断，不作门禁豁免。

## 修复记录（2026-12-08）

- **真实缺陷点**：`resolveDeadlineCases`（lang/c/vm/core/sync/channel.cc）发送分支在 `data->sendWaiters.erase(it)` 之后读 `it->consumed`——erase 使迭代器失效，libc++ deque 按新活跃区间重注解容器，后读落在注解尾区（ASan container-overflow；换 std::list 即真 UAF）。超时恢复路径（deadline 计时器唤醒）里条目未消费时正是此路径，测试 3/3 确定性命中。
- **根因修正**：票据原嫌疑（跨线程裸指针/park 窗口条目票据）不成立——全文件变异站点逐一复核，唯一 erase 后读就是这一处；fault 现场在 `$_1`（内联的 resolveDeadlineCases 代码，非 teardownState 的 deregister 循环，反汇编 lambda 编号归属此前误判）。claim 协议与 scan-break-rescan 加固正确但非本故障点，保留。
- **修复**：erase 前快照 `closedByClose` 与 `consumed` 两个布尔，erase 后只使用快照值；注释记录失效语义。全文件其余 erase 站点复核无同类模式。
- **验证**：`tests/coroutine/test_channel_select_fifo_deadline.al` 直跑 5/5 全绿（修复前 ASan 构建 3/3 SIGABRT）；coroutine 聚焦回归双轮 185/185（缓存创建轮 + 缓存加载轮，含 stress 轮），无回归。coroutine 类回归门恢复。
