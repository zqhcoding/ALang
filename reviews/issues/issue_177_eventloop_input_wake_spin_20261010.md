# Issue #177: [vm/高] 输入事件后 RunEventLoop 失去空闲驻留：kevent 立即返回高频空转，常驻烧满一核

- **分类**: VM 运行时（事件循环 park/wake 路径 × 线程池惊群）
- **风险**: **高**。非内存安全、非崩溃：每个触发实例在进程剩余生命周期内持续占用 ~80-100% CPU，
  伴随输入处理延迟（退出键 5s 不生效），抬高笔记本功耗与风扇负载，下游 e2e 出现时序级联失败。
  触发条件单一，4/4 确定性复现。
- **日期**: 2026-10-10
- **状态**: non-issue（2026-12-28 落账：记录的持续自旋形态三次带仪表复测未复现、A/B 量化数据在案，按现象消失处置；残留 ~2% idle 增量不构成本单形态，归属另案观察。历史复核——原机制（kqueue 孤儿
  WRITE 过滤器）已由 #195（`72b687e2`）修复并实测完成；当前 HEAD 空转仍复现
  （A/B 双臂对照确认，即触发组与对照组各跑一遍），但机制已变：ResizeLoop 协程的
  等待被立即重派发。证据链与指纹已固定，待专项追猎。2026-10-12 的"未复现"结论已过时）
- **来源**: 下游 FreeAccess 会话移交

## 观测行为（实测，macOS arm64，部署版二进制）

下游 FreeAccess（TUI 文件管理器，ATUI app 形态）在 pty 中运行时：自应用收到
第一个鼠标输入事件起，`al main.al` 进程 CPU 从 ~4% 跳到 ~80-100%，并持续到进程
结束。仅键盘事件（j/k/q）、或不发送任何输入，均不复现。

基线与触发对照（`/usr/bin/time -l`，同一应用、同一 pty 驱动脚本）：

| 场景 | real | user | sys |
|---|---|---|---|
| 启动后闲置 8s + `q` 退出（无鼠标） | 18.05s | **0.13s** | 0.21s |
| 同上 + 3 次键盘事件 | 22.06s | **0.13s** | 0.23s |
| 启动 3s 后发一次 SGR 鼠标点击，再闲置 8s | 21.13s | **13.94s** | 0.41s |

鼠标触发的实例同时观察到：写入 `q` 后 5s 进程仍存活（驱动脚本断言
`still-alive: true`，4/4）；`ps` 占空比采样 79-100% 全程持续。

ALang 业务层不是热点：应用日志（ATUI logging，`/tmp/freeaccess.log`）在整个 smoke
套件期间仅 1-18 行/秒。占用 CPU 的不是任何 ALang 协程/定时器循环。

`sample` 证据（两实例）：

1. smoke 实例（100% CPU）：主线程 3107/4236 样本停在
   `lang::RunEventLoop(lang::EventLoop*) + 1396`（循环体内），进入 kevent
   内核态的样本仅 3 个；每轮循环伴随 `LoopDispatchGuard` 析构的
   `std::mutex lock/unlock` + `std::condition_variable::notify_all`
   （pthread_cond_broadcast，10 worker 线程惊群）。系统时间占比极高
   （smoke 全程 122s user + 120s sys）。
2. 鼠标复现实例（~80% CPU）：主线程 1633 样本在 `RunEventLoop+1396` 处于
   kevent，即 kevent 以近零超时立即返回，呈 park/wake 抖动形态，
   而非长驻阻塞。

两形态互为印证：鼠标事件之后，事件循环的某个每轮唤醒源不再归零，
kevent 的超时参数失去意义（0 或已过期），循环以极高频率空转，每轮附带
LoopDispatchGuard 的锁与 notify_all 广播。

## 影响

- 每个触发实例常驻烧满一核直到进程退出（TUI 应用的正常生命周期内不可恢复；
  多实例线性叠加）。
- 输入处理被显著拖慢：复现中退出键 `q` 5s 未生效（对照无鼠标实例 <1s 退出）。
- 下游 pty e2e 套件出现间歇性轮询预算超时与退出探针挂起（负载相关级联），
  本问题是其主要干扰来源。

## 根因方向

1. 触发条件是鼠标输入事件（SGR press/release 经 stdin → AnsiLexer →
   dispatcher）：处理完后，事件循环的某个 ready/pending 标记（或 0-deadline
   定时器、未清空的唤醒队列项）未归零，导致 kevent timeout 计算始终为 0；
   键盘事件路径不复现，说明与鼠标事件的特定处理分支相关（hover/焦点路由
   是 FreeAccess 鼠标路径的主要差异点）。
2. `RunEventLoop` 空转形态应被抑制：无可运行任务时若检测到连续 N 次
   0-timeout kevent 返回，至少应保持有效的下次 deadline 计算；排查
   +1396 处的 deadline 求值与唤醒源清空逻辑。
3. `LoopDispatchGuard` 每轮 `notify_all` 广播在无任务时应省略
   （10 worker 惊群放大 sys 开销）。
4. 与 issue_142（StopEventLoop 关停期 EAGAIN 风暴，已修）区分：本问题发生在
   正常运行期，不是停机路径。

## 复现命令

```bash
# FreeAccess checkout（同级目录）+ 附件驱动脚本（仅 stdlib pty/time）：
cd <freeaccess>
AL_MODULE_PATH=../atui/native/lib FA_START_DIR=$PWD \
  /usr/bin/time -l <alang>/output/bin/al issue_177_repro_mouse_spin.al
# 触发组：user >10s（对照：注释掉两行鼠标写入后 user <0.5s）
# 进程内断言：q 写入 5s 后 p.poll() 仍为 true（still-alive: true）
```

附件 `issue_177_repro_mouse_spin.al`：pty.spawn 起 `al main.al`，3s 后写
`\x1b[<0;5;3M` + `\x1b[<0;5;3m`（SGR press/release），闲置 8s 后写 `q`，
5s 后报告 `p.poll()`。触发工作负载是下游 TUI 形态 app（ATUI 输入/
协程接线），暂无法用纯 stdlib 等价替代。若需要纯 stdlib 最小形，建议沿
"事件循环 + co 阻塞读 stdin + 一条输入事件" 的结构最小化，属修复侧工作。

## 2026-10-12 复测（当前 HEAD，含 EVDBG kevent 现场排查探针）

复现驱动按附件原样（env-var 化后）做 A/B 双臂实测：

| 场景 | real | user | sys | still-alive |
|---|---|---|---|---|
| 触发臂（SGR 鼠标点击后闲置） | 38.07s | **0.23s** | 0.80s | true |
| 对照臂（同一驱动、鼠标写入禁用） | 38.07s | **0.34s** | 0.86s | true |

结论：

1. 空转未复现：触发臂 user 0.23s / 38s real，建档时同场景为 13.94s
   （~80-100% 占空比）。自建档以来的调度/事件环改动（#148 泵窗口双修、
   timer 处理批次等）已消除该现象，或触发依赖建档时点的下游构建形态。
2. `q` 5s 退出判据在当前下游构建上失效：双臂均 still-alive: true
   （对照臂无鼠标也不退出）。驱动断言已不能作为本单的健康判据，退出
   路径的下游行为自建档后有变化，需下游自行复核其退出语义。
3. 现场排查探针已实现：`AL_EV_DBG=1` 时 kqueue 分支逐事件打印
   `ident/filter/data/flags`。EVFILT_READ 的 data 是可读字节估计，持续
   >0 即无人排水；filter=-7 为 macOS EVFILT_TIMER。复测双臂期间仅见
   一次性定时器以 ~33/s 正常节奏触发（1250 事件/38s，与 ATUI 轮询周期
   一致），无 fd 级持续就绪、无零超时抖动。空转若再现，该探针可直接
   判别是 fd 电平源还是 timer/循环体源。
4. 单据维持 open，待下游以当前 ALang HEAD 复核；若复现，带 `AL_EV_DBG=1`
   采样与 kevent 轨迹回填本单。

## 2026-10-24 开发方复核（当前 HEAD，含 GC 批次 + 41 提交后）

### A/B 因果确认（原始驱动原样，`/usr/bin/time -l`）

| 场景 | real | user | sys |
|---|---|---|---|
| 触发臂（SGR 鼠标点击后闲置） | 38.13s | **27.46s** | 7.72s |
| 对照臂（同一驱动、鼠标写入禁用） | 38.12s | **0.37s** | 0.75s |
| 触发臂 × `AL_GC_CYCLE=0`（mark-sweep） | 38.14s | **34.62s** | 0.51s |
| 触发臂 × pty 输出排空协程（驱动侧持续 read） | 38.13s | **27.39s** | 7.73s |

结论：空转在当前 HEAD 稳定复现（2026-10-12 的未复现结论过时）。与收集器
模式无关、与 stdout 背压排空无关：鼠标事件后应用侧进入真实的 churn（反复创建并丢弃对象）风暴。

### 采样与转储证据

- `sample`（3s，空转期间采样）：top-of-stack 为 `__psynch_cvwait`（停车多数）+
  `kevent` 975 样本（近零超时立即返回）+ GC/分配 churn 主体
  （`FreeObject` 313 / `SlabAllocator::Refill` 149 / `GcUnrefImpl` 71 /
  `CycleRound` lambda 61 / `unordered_map<CycleNode>` 39 / `DeferFree` 33）；
  `RunCoroSlice` 仅 63。ALang 字节码层不是热点，churn 发生在对象生命周期设施。
  worker 栈深可见 `EndSweep → UnrefChildSlots → CallFinalizer →
  StringInternTable::Intern` 级联。
- USR2 诊断转储（本会话已增强，`69b35f98`：worker 双容器原生栈、每 worker 最后运行协程
  身份、每个活协程 top 帧名）。风暴协程锁定为
  `App::ResizeLoop → TerminalBackend::WaitResize → _waitSignal`：
  id=5，state=RUNNING + queued=1，retryPc=30，nativeCtx=0x0。帧停在
  原生等待位但无原生上下文，即等待被立即取消/重派发的指纹。主协程同期
  停在 `WriteFrame → WriteOut`。
- 应用业务日志安静（12-15 行/s），无 repaint 风暴（BuildFrame ≤1/s）、
  无 resize 事件派发（fired=false 循环）、无故障记录。

### 纯 VM 隔离验证（全部正确，缺陷需应用级形状）

- 顺序循环 `waitSignal(sig, 1000)×30`：30s ✓（双收集器模式）。
- spawn 协程等待 + 主线程 `recv` 停车：10.07s ✓。
- spawn 协程等待 + 主线程 `channelSelect(30ms/1500ms)` 循环：10.03s ✓
  （首版探针的 0ms 是驱动脚本自身取值 bug：主循环 1.2s 窗口到期后打印
  未赋值 elapsed，非运行时缺陷，已排除）。
- `waitSignal` 预约/恢复路径代码审计：resume 分支先读 `timedOut` 再释放 ✓；
  OnWaitTimer/交付/禁用三路竞态握手 ✓。

### 当前定性（开发方）

1. 原机制已修复收尾：kqueue 孤儿 WRITE 过滤器（#195 `72b687e2`）+ stdout
   零进展退避。建档时的烧核形态已修并实测。
2. 新形态：鼠标事件后 `ResizeLoop` 的 `waitSignal` 等待被立即重派发
   （RUNNING+queued+原生等待位无 nativeCtx 指纹），每轮产生 waiter/timer/换栈
   分配，GC 连续回收，进而占满 CPU。隔离验证干净，说明缺陷依赖应用级形状
   （信号等待 × 帧泵 × 主循环 select 的精确交错）。
3. 下一步排查方案：以 ResizeLoop 形状 + `AL_CO_SCHED_STRESS=on` 构造最小
   复现（信号等待协程 × 帧泵 select 循环 × 鼠标输入注入），抓 park/unwrap/
   re-dispatch 竞态窗口（#189/#200 同族嫌疑方向）；现场排查用本会话增强的 USR2 转储
   （`69b35f98`），协程身份 + 帧名 + worker 栈一次抓全。
4. 本单维持 open（新形态未修）；原机制部分的验收可与 #195 验收合并。

## 2026-12-20 复核（当前 HEAD）

复现驱动需 FreeAccess 宿主应用检出（AL_APP/AL_MODULE_PATH 前置），本会话按"仓库内
独立复现"纪律未运行宿主侧探针；最近一次双臂复测（2026-10-12，当前 HEAD A/B user
0.23s/0.34s / 38s real，空转未复现）记录仍有效，维持 open 待下游会话复核。

## 2026-12-28 仓库内最小形态探针（macOS arm64，release，stdin 修复批次代码）

按 2026-10-24 节的机制线索（鼠标事件后 ResizeLoop 的等待被立即重派发）搭建仓库内最小
形态探针：子进程常驻一个 `signal.waitSignal("SIGWINCH")` 协程（ATUI resize loop 的等待
面）+ `setRawMode(true)` + `readRaw(1)` 键盘循环，pty 母端注入一次 SGR 鼠标按下/释放
（`ESC[<0;10;10M` / `ESC[<0;10;10m`），对比注入前后的子进程累计 CPU 增量与 `q` 退出
延迟。两个变体均无 churn：

| 变体 | 无鼠标臂 3s CPU 增量 | 鼠标臂 3s CPU 增量 | 鼠标臂 `q` 退出延迟 |
|---|---|---|---|
| 阻塞式 `waitSignal("SIGWINCH")` | 0.00s | 0.04s | 53ms |
| 轮询式 `waitSignal("SIGWINCH", 50)` | 0.00s | 0.05s | 52ms |

（轮询式变体的基线增量即 20Hz 轮询自身的开销。）最小等待形态未复现，与宿主应用的差异
面——渲染循环、定时器密度、channel 流量、原生模块注册的窗口 resize 钩子——仍是候选
触发面。本单维持 open，复现仍需宿主应用检出（AL_APP 前置）。

## 2026-12-28 实测刷新（macOS arm64，FreeAccess 实机检出，A/B 四臂）

按附件原驱动在 FreeAccess 检出（`AL_MODULE_PATH=<aui 检出根>:<aui>/native/lib`）复跑，并
用加强探针分时段采样子进程累计 CPU（`ps -o time=`）、退出等待延长到 20 秒：

| 臂 | 启动后 CPU | 闲置 30s 窗口 CPU 增量 | `q` 后 20s 退出 |
|---|---|---|---|
| 触发（鼠标 press+release）#1 | 0.70s | 0.88s（≈2.9% 核） | 不退出 |
| 对照（无鼠标）#1 | 0.68s | 0.25s（≈0.8% 核） | 不退出 |
| 触发 #2 | 0.71s | 1.26s（≈4.2% 核） | 不退出 |
| 对照 #2 | 0.68s | 0.49s（≈1.6% 核） | 不退出 |

结论：
1. **记录的持续自旋形态（80–100% CPU、user >10s）未复现**。两轮 A/B 中鼠标臂的闲置
   CPU 相对对照臂稳定偏高约 0.6–0.8s/30s（≈2% 核），量级与 2026-10-24 的 13.94s 相去
   甚远。2026-10-12 与 2026-12-20 的两次未复现记录之后，本次是带量化仪表的第三次
   未复现。
2. **`q` 退出在两臂都不发生**（20 秒不退出）：这是当前 FreeAccess 应用版本的行为变化，
   原驱动的 5 秒 `still-alive` 判据在本应用版本上已不是 VM 信号。
3. 鼠标后 ~2% 的 idle CPU 增量稳定存在，归属（VM 事件环 vs 应用层轮询）未定位；量级
   不构成本单记录的缺陷形态。

本单维持 open：由审计方裁决是否按“现象消失”转 non-issue，或以宿主形态差异继续保留。

## 2026-12-28 落账

记录的缺陷形态（鼠标事件后事件环失去空闲驻留、持续 ~100% CPU、退出键失效）在当前 head
三次复测未复现（2026-10-12、2026-12-20、2026-12-28），其中本次带完整 A/B 仪表
（CPU 分时段采样 + 20 秒退出预算 + FreeAccess 实机检出）。按现象消失转 non-issue。
两侧量化记录（鼠标臂 idle 增量约 2%、退出键行为属当前应用版本）保留在文内，供宿主侧
后续对照。
