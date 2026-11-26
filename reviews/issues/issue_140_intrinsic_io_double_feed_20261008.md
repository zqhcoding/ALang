# 140 — [tests/coroutine] test_co_intrinsic_io.al 双重投喂形态在当前 stdin 语义下不可满足（Windows 默认轮必挂）

- **分类**: 测试设计债（tests/coroutine/test_co_intrinsic_io.al × stdin 队列语义）
- **风险**: 中（套件固定红点，掩盖新增回归；VM 实现本身无实证缺陷）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过（macOS 守卫 + 全量套件绿；Windows 默认轮 W7 复核中））

## 现象（实测，Windows 11，HEAD = b314df11）

`tests/coroutine/test_co_intrinsic_io.al` 在默认调度轮必挂：

- `assert(c3.result == "hello line\n")` 失败，实测 `c3=[Xhello line\n] len=16`。
- 三轮套件实测（2026-10-08，run.ps1 -fresh）：默认轮 FAIL、单 worker 轮 FAIL、stress 轮 PASS。
  判决随调度模式摆动，runner 的 Final Summary 标记"scheduling-related bug suspected"。

## A/B（基线二进制与改动二进制对照）定位：与 watchdog 修复无关（预存在）

将 #139 的 watchdog 改动（sysmon.cc/h + vm.cc 泵接线）整体 stash 出基线二进制后对跑：

| 探针 | 基线（HEAD 原样） | watchdog 二进制 |
|---|---|---|
| 默认模式 ×5 | 5/5 FAIL | 5/5 FAIL |
| stress 模式 ×5 | 4/5 PASS | 2/5 PASS |

两个二进制在默认轮表现完全一致。失败在 watchdog 改动之前就存在，stress 轮的通过率
差异是对调度敏感的抖动。

## 机理：7725a4a7 自己引入的不可满足形态

7725a4a7（2026-09-11，"unify stdin EOF semantics across all four read paths"）给四个
coroutine 读取对追加了主协程侧预投喂（`feedInput("X")` 在 `co ReaderRaw()` 之前），
注释明确动机：runner/SSH 下真实 stdin 已关闭，EOF 标记会跑赢 feeder 协程的投喂，
reader 会看到 kEof 而不是队列数据。但该提交保留了原有的 feeder 协程
（`FeederRaw` 等，各自再 `feedInput` 同槽位的同内容数据）。

结果：每个 reader 消费的是主协程预投喂，feeder 协程投喂的那份永久停留在队列里，
毒化下一个 reader 的读取链：

1. 预投喂 `"X"` → `c1` readRaw(1) 消费掉；`FeederRaw` 的 `"X"` 留在队首。
2. `c3` readLine 时队列已含 `"hello line\n"`（预投喂），readLine 逐条累积直到换行 →
   返回 `"Xhello line\n"` ≠ `"hello line\n"` → 断言必挂。
3. 同理 `FeederLine`/`FeederInput`/`FeederStdinOp` 的投喂继续毒化 c5/c7/非协程段。
4. stress 轮偶尔通过：激进抢占把残留字节改道进了 c1 的单字节 drain（排空）路径（1-of-5 抖动，
   非稳定通路）。

即：在"预投喂保活 + feeder 保活"同时成立时，每个槽位被投喂两次，第二次永远多余，
该形态在当前队列语义（readLine 累积至换行、readRaw 只取 n 字节）下不可满足。

## 影响

- 套件默认轮固定红点，且判决跨轮不一致。这干扰"失败即回归"的判读，
  #139 watchdog 验证期间被迫额外做 A/B 才能排除嫌疑。

## 修复方向

二选一，需要重设计而非删边角：

1. **保留预投喂，删除 feeder 协程**：liveness（reader 不会无限等待）有保障，但丢失
   "coroutine 上下文调用 feedInput（intrinsic 让出路径）"的覆盖。需先确认该路径
   是否已在别处覆盖（pty stdin-starvation（无输入可读）场景覆盖的是 park/wake（挂起/唤醒）次序，不是 feed 来源）。
2. **保留 feeder，改造投喂拓扑为流水线**：第 k 个 feeder 投喂第 k+1 个槽位的数据，
   末端 feeder 投喂非协程段首条数据；但 k+1 reader 的 EOF 竞速保护随之失效，
   需要给"由 coroutine 投喂的数据"一条免受 closed-stdin EOF 抢跑的通路
   （例如 feeder 投喂先于 reader 创建的顺序保证，或 feedInput 队列与 EOF 哨兵的优先级规则）。

不建议把 readLine 改成"丢弃队首无换行残片"来迁就本测试。那会改动四条读取路径的
共享语义（vm.cc DrainInputQueueBytesLocked / ConsumeInputQueueLine），超出测试修复范畴。

## 复现

```powershell
# Windows, 仓库根目录
output\bin\al.exe tests\coroutine\test_co_intrinsic_io.al
# 预期（缺陷态）：c3 断言失败，打印 Xhello line\n 相关断言信息
```

## 关联

- 引入提交：7725a4a7（2026-09-11）。
- 与 #139 watchdog 验证交叉：A/B 排除记录见本单"现象"节；
  #139 的修复不依赖本单，可独立落地。
- 测试文件暂保持原样未提交改动，作为本单载体。
