# Issue #177 — [vm/高] 输入事件后 RunEventLoop 失去空闲驻留：kevent 立即返回高频空转，常驻烧满一核

- **分类**: VM 运行时（事件循环 park/wake 路径 × 线程池惊群）
- **风险**: **高**（非内存安全、非崩溃：每个触发实例在进程余生持续烧 ~80-100% CPU；
  伴随输入处理延迟（退出键 5s 不生效）；笔记本功耗/风扇；下游 e2e 时序级联失败。
  触发条件单一、确定性 4/4 复现）
- **日期**: 2026-10-10
- **状态**: open（2026-10-12 复测：空转在当前 HEAD 未复现（见文末复测节）；
  等下游以当前构建复核后定论。2026-10-20 注记：#195（`72b687e2`）修复的
  kqueue 孤儿 WRITE 过滤器（UnwatchFd 合并 EV_DELETE 在首个 ENOENT 处截断，
  stdout 电平触发持续派发到空 watcher 表）正是本单「输入后 RunEventLoop
  空转烧满一核」的机制本体——写者一次 EAGAIN 停车并排空即永久进入该状态；
  #195 修复后 pty 背压探针空闲窗 CPU 100%→0.6%（配方与数据见
  tofix_issue_195.md）。本单下游复核可直接以 #195 修复后构建执行，预期转绿）
- **来源**: 下游 FreeAccess 会话移交

## 观测行为（实测，macOS arm64，部署版二进制）

下游 FreeAccess（TUI 文件管理器，ATUI app 形态）在 pty 中运行时：**自应用收到
第一个鼠标输入事件起，`al main.al` 进程 CPU 从 ~4% 跳到 ~80-100% 并持续到进程
结束**。仅键盘事件（j/k/q）、或不发送任何输入，均不复现。

基线与触发对照（`/usr/bin/time -l`，同一应用、同一 pty 驱动脚本）：

| 场景 | real | user | sys |
|---|---|---|---|
| 启动后闲置 8s + `q` 退出（无鼠标） | 18.05s | **0.13s** | 0.21s |
| 同上 + 3 次键盘事件 | 22.06s | **0.13s** | 0.23s |
| 启动 3s 后发一次 SGR 鼠标点击，再闲置 8s | 21.13s | **13.94s** | 0.41s |

鼠标触发的实例同时观察到：写入 `q` 后 5s 进程仍存活（驱动脚本断言
`still-alive: true`，4/4）；`ps` 占空比采样 79-100% 全程持续。

ALang 业务层不热：应用日志（ATUI logging，`/tmp/freeaccess.log`）在整个 smoke
套件期间仅 1-18 行/秒——烧 CPU 的不是任何 ALang 协程/定时器循环。

`sample` 证据（两实例）：

1. smoke 实例（100% CPU）：主线程 3107/4236 样本停在
   `lang::RunEventLoop(lang::EventLoop*) + 1396`（循环体内），**进入 kevent
   内核态的样本仅 3 个**；每轮循环伴随 `LoopDispatchGuard` 析构的
   `std::mutex lock/unlock` + `std::condition_variable::notify_all`
   （pthread_cond_broadcast，10 worker 线程惊群）。系统时间占比极高
   （smoke 全程 122s user + 120s sys）。
2. 鼠标复现实例（~80% CPU）：主线程 1633 样本在 `RunEventLoop+1396` 处于
   kevent——即 kevent 以**近零超时立即返回**的 park/wake 抖动形态，
   而非长驻阻塞。

两形态互为印证：鼠标事件之后，事件循环的某个 per-iteration 唤醒源不再归零，
kevent 的超时参数失去意义（0 或已过期），循环以极高频率空转，每轮附带
LoopDispatchGuard 的锁与 notify_all 广播。

## 影响

- 每个触发实例常驻烧满一核直到进程退出（TUI 应用的正常生命周期内不可恢复；
  多实例线性叠加）。
- 输入处理被显著拖慢：复现中退出键 `q` 5s 未生效（对照无鼠标实例 <1s 退出）。
- 下游 pty e2e 套件出现间歇性轮询预算超时与退出探针挂起（负载相关级联），
  本问题是其主要噪声源。

## 根因方向

1. 触发面：**鼠标输入事件**（SGR press/release 经 stdin → AnsiLexer →
   dispatcher）处理完后，事件循环的某个 ready/pending 标记（或 0-deadline
   定时器、未清空的唤醒队列项）未归零，导致 kevent timeout 计算恒为 0；
   键盘事件路径不复现，说明与鼠标事件的特定处理分支相关（hover/焦点路由
   是 FreeAccess 鼠标路径的主要差异面）。
2. `RunEventLoop` 空转形态应被抑制：无可运行任务时若检测到连续 N 次
   0-timeout kevent 返回，至少应保持有效的下次 deadline 计算；排查
   +1396 处的 deadline 求值与唤醒源清空逻辑。
3. `LoopDispatchGuard` 每轮 `notify_all` 广播在无任务时应省略
   （10 worker 惊群放大 sys 开销）。
4. 与 issue_142（StopEventLoop 关停期 EAGAIN 风暴，已修）区分：本问题在
   **正常运行期**，非停机路径。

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
5s 后报告 `p.poll()`。注：触发工作负载是下游 TUI 形态 app（ATUI 输入/
协程接线），暂无法用纯 stdlib 等价替代——若需要纯 stdlib 最小形，建议沿
"事件循环 + co 阻塞读 stdin + 一条输入事件" 的结构最小化，属修复侧工作。

## 2026-10-12 复测（当前 HEAD，含 EVDBG kevent 取证探针）

复现驱动按附件原样（env-var 化后）A/B 双臂实测：

| 场景 | real | user | sys | still-alive |
|---|---|---|---|---|
| 触发臂（SGR 鼠标点击后闲置） | 38.07s | **0.23s** | 0.80s | true |
| 对照臂（同一驱动、鼠标写入禁用） | 38.07s | **0.34s** | 0.86s | true |

结论：

1. **空转未复现**：触发臂 user 0.23s / 38s real（建档时同场景为 13.94s，
   ~80-100% 占空比）——自建档以来的调度/事件环改动（#148 泵窗口双修、
   timer 处理批次等）已消除该显形，或触发依赖建档时点的下游构建形态。
2. **`q` 5s 退出判据在当前下游构建上失效**：双臂均 still-alive: true
   （对照臂无鼠标也不退出）——驱动断言已不能作为本单的健康判据，退出
   路径的下游行为自建档后有变化，需下游自行复核其退出语义。
3. **取证探针已落地**：`AL_EV_DBG=1` 时 kqueue 分支逐事件打印
   `ident/filter/data/flags`（EVFILT_READ 的 data=可读字节估计——持续
   >0 即无人排水；filter=-7 为 macOS EVFILT_TIMER）。复测双臂期间仅见
   一次性定时器以 ~33/s 正常节奏触发（1250 事件/38s，与 ATUI 轮询周期
   一致），无 fd 级持续就绪、无零超时抖动——空转若再现，该探针可直接
   判别是 fd 电平源还是 timer/循环体源。
4. 单据维持 open，待下游以当前 ALang HEAD 复核；若复现，带 `AL_EV_DBG=1`
   采样与 kevent 轨迹回填本单。
