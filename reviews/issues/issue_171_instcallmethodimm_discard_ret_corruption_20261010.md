# Issue #171: [vm/高] InstCallMethodImm 丢弃返回值路径造成静默状态损坏：特定方法体形态下兄弟协程事件处理停摆（后期可演变为 SLABDBL double free SIGSEGV）

- **问题编号**: 171
- **问题分类**: VM 运行时缺陷（动态方法调用 `InstCallMethodImm` 的返回值/槽位处理；静态语义无偏离，纯运行时损坏）
- **风险等级**: 高。没有任何 ALang 层异常，也没有输出差异，事件协程静默死亡；同一进程后续还可能触发 slab double free 导致 SIGSEGV
- **日期**: 2026-10-10
- **状态**: resolved。2026-11-07 审计方验收通过：共享 retainer 注册表的 8339c910 diff 审读通过（2026-10-26 记录在案），树内迭代器 destroy 守卫测试绿。下游 A/B 复跑因 atui 应用层漂移无法进行，按平台受限裁定，以代码审阅方式验收


## SPEC 中预期行为引用

`A_LANG_SPECIFICATION.md` §7.5.2（带返回值的方法）/ §7.9（继承与方法解析）：

- 方法调用的返回值是普通表达式值：调用方在语句位置丢弃返回值时，不得产生任何可观测副作用；
- 同一程序内其余协程（channelSelect/recv 等待中）的语义不受任何方法调用影响。

也就是说：对同一对象逐帧调用同一个只读方法（方法体只读字段、调用纯函数、构造局部容器并返回），且调用结果被丢弃时，无论方法体用哪种等价写法，程序的可观测行为必须一致，兄弟协程必须持续收到通道消息。

## 实际观察（实测，ATUI 下游 e2e 场景内）

宿主是 ALang TUI 应用，三个协程常驻：input 协程用 `channelSelect([[evCh,"recv"]], timeout)` 停等，resize 和 timer 协程同样停等。主协程的帧循环内，对聚焦 widget 逐帧做动态方法调用并丢弃返回值。

A/B 对照：字节级输出完全一致，行为相反，每侧各 3 次复跑结果确定。

聚焦对象为 `CodeEditor`（三层继承 CodeEditor→CodeWidget→(ScrollableMixin, Widget)）。帧循环调用其 `CursorCell()`，方法体内部经 `CursorViewportPos()` 构造 `{"x": cx, "y": cy, "visible": <bool>}`，再按值转成返回对象/void。滚轮事件驱动 `_scrollY` 递增：

| 方法体形态 | 滚轮事件处理 |
|---|---|
| `CursorViewportPos()` 返回 dict，`visible` 计算为 true（scrollY=0 帧） | 正常：逐帧重绘输出 |
| 同一方法，`visible` 计算为 false（scrollY≥1 帧）之后 | input 协程停止收到事件：滚轮不再产生任何帧输出（acc 字节数冻结），缓冲不再滚动；键盘事件仍正常处理；app 不退出，也没有任何 ALang 异常 |
| 同场景移除该方法（动态调用回落到基类 `CursorCell()`=void） | 恢复正常 |

决定性细节：两个分支的帧输出字节完全相同（调用结果被丢弃，帧尾序列始终为 `\x1b[1;1H`）。可观测差异只能来自调用本身造成的 VM 状态损坏，而非任何 ALang 层逻辑。等价变形实验矩阵（在同一宿主内逐条替换方法体）：

- 触发损坏的形态：返回 `{"x": <int 局部>, "y": <int 局部>, "visible": false}`；`visible = <局部> >= <局部>` 计算出的 false；含嵌套方法调用和模块级函数调用的复合方法体
- 不触发的形态：`return {"a": 1}`；`return false`（裸 bool）；`return {"v": false}`（单键 dict）；返回 int 局部/字段读取；同一 dict 但 `visible` 为 true

也就是说，损坏与否取决于被丢弃的返回容器的内容值（false 还是 true）与形态。指向返回值 Slot 的生命周期处理（引用计数、写屏障、slab 归还）在特定值形态下写坏了相邻的 VM 状态。

现场二（后期演变，同进程观察到一次）：调试探针在动态调用体内引用未定义符号（NameError，属探针自身错误），错误沿未捕获路径传播时，VM 中止：

```
[SLABDBL] double free: ptr=0x8074bfe50 bucket=0 size=8
[CRASH] why: SIGSEGV
 3   al  lang::vm::SlabAllocator::Free(void*, unsigned long)
 4   al  lang::vm::SlabAlloc<lang::vm::Slot>::deallocate(lang::vm::Slot*, unsigned long)
 5   al  std::vector<lang::vm::Slot, lang::vm::SlabAllocator<lang::vm::Slot>>::emplace_back_slow_path<lang::vm::Slot const&>(lang::vm::Slot const&)
 9   al  lang::vm::VM::InstCallMethodImm(unsigned long, unsigned char)
10   al  lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)
```

`InstCallMethodImm` 内 `vector<Slot, SlabAlloc<Slot>>` 扩容（push_back 慢路径）命中已归还的 slab 槽位，这是一次与方法调用帧槽位 vector 相关的 double free。NameError 本身在独立程序内经 try/catch 循环 200 次全部干净捕获（`caught=200`）。SIGSEGV 只在多协程宿主的该调用路径出现，未能按需复现（5/5 干净）。因此本现场只作为同一嫌疑区域的伴随不稳定证据附记，不作为独立定性依据。

## 根因方向

问题在 `InstCallMethodImm` 的被调方返回值槽位管理。当返回值是新分配的容器（dict）且内含 false 布尔值，而调用方丢弃结果时，返回值 Slot 的释放/复用与 GC 写屏障的交互存在越界写或重复归还（slab double free 是这一损坏在后端的暴露形式）。损坏先于崩溃出现，表现为相邻协程的运行切片状态被写坏（事件协程的 channelSelect 不再醒来）。修复方向：核查 InstCallMethodImm 的返回值 Slot 在「调用方丢弃」路径上的 free 时机，以及 `vector<Slot>` 扩容期间旧指针的存活保证（push_back 慢路径重分配时，被丢弃返回值的 Slot 引用是否仍被根集/帧持有）。

## 影响

- 任何「逐帧调用 widget 只读方法并丢弃返回值」的合法 ALang 形态都不可用，只要该方法返回含 false 值的容器，CodeEditor 即属此类（涉及 ATUI 帧尾光标恢复契约 `Widget.CursorCell()`，ATUI-04 §4.3/ATUI-06 §2）。ATUI 侧已改用 TextInput/TextArea（返回 Point、不含 false 容器）完成落地；CodeEditor 实现被本缺陷阻断并撤下。
- ALang 层没有规避手段：等价方法体形态之间出现行为差异，这本身就是缺陷。普通业务代码若存在同形态调用（丢弃含 false 的 dict 返回值），同样暴露于静默事件丢失与后期 SIGSEGV 风险。

## 复现命令

宿主仓库 checkout（atui 与 alang 同级）：

```bash
cd <atui-checkout>
# 现场一（A/B）：在 atui/widget/code_editor.al 的 CodeEditor 内加入：
#   function CursorCell() { ... return CursorViewportPos() 转换 ... }
#   （即经 CursorViewportPos() 的 {"x","y","visible"} dict 返回 Point|void）
AL_MODULE_PATH=native/lib output/bin/al tests/e2e/e2e_code_editor_wheel.al
#   → FAIL: wheel-edit viewport（滚轮停摆）；移除该方法后同命令 4/4 PASS。
# 行为探针（滚轮字节记账，左编辑器 wheel0/wheel1 增量与行内容）：
#   见 ticket 讨论记录中的 probe 脚本（WheelDown(10,10) ×2 + acc 长度对照）
# 现场二（SIGSEGV，按需不可复现）：同宿主内动态调用体引用未定义符号、
#   未捕获传播时观察到一次（backtrace 见上）。
```

独立最小化（stdlib only）先后尝试三次（简单循环丢弃；channelSelect 读协程 + 深类链 + 嵌套调用 + churn（反复创建并丢弃对象）分配 + scroll 翻转），均未触发。触发依赖完整宿主（pty 读协程 × 帧循环 × 原生 CellBuffer 交错），因此按移交规则以本 ticket 承载，附现场命令与证据。

## 补充现场三（2026-10-12，FreeAccess smoke e2e：普通操作路径 SIGSEGV，约 1/4 复现率）

在一个不含任何丢弃返回值形态的普通应用运行过程中，同一 slab 损坏签名再次出现，
且此次直接以 SIGSEGV 终止进程，而不是先兆性的协程停摆。宿主为 FreeAccess
TUI（剪贴板操作 + 滚轮 + 编辑器预览的常规交互流），崩溃发生在启动后约
1 分钟的 clipboard/wheel 区段：

```
[CRASH] why: SIGSEGV
[CRASH] created: 2026-10-12T03:39:23Z (epoch 1791776363, steady 3883437 ms)
[CRASH] dump file: <TMPDIR>/.../al_crash_20261012T033923Z_58364.log
（屏幕可见栈帧，与现场一同型）
4   al  _ZN4lang2vm9SlabAllocINS0_4SlotEE10deallocateEPS2_m + 64
```

**事实复现命令**（FA smoke 套件，81 项检查约 5.5 分钟持续交互，复现率约
1/4：4 次连续会话中 1 次崩溃，其余零散失败后重跑通过）：

```bash
cd <fa-checkout>
AL_MODULE_PATH=../atui/native/lib output/bin/al tests/e2e/smoke.al
```

失败时屏幕被崩溃转储文本占据。e2e 断言捕获到 `SlabAlloc<Slot>::deallocate`
栈帧；决定性关键行已摘录进上面的代码块，原始捕获文本按现场排查记录规则删除、
不随单入库。该套件即为事实上的复现载荷：常规
widget 树（输入框/列表/编辑器/内嵌终端占位）× pty 输入协程 × 帧循环 ×
原生 CellBuffer 交错，业务代码全部为普通 ALang，没有丢弃返回值形态。
这说明根因的损坏范围宽于 InstCallMethodImm 的丢弃路径，问题在协程/原生交错的
Slot 生命周期管理本身。现场一的「静默停摆」与本现场的「直接 SIGSEGV」
是同一损坏的两种表现。

影响修正：风险从「特定调用形态触发」上调为「长时运行的多协程 TUI 应用
随机崩溃（分钟级尺度 ~25% 复现）」。

## 2026-10-13 Phase-1 定位（确定性 A/B 复现 + 受害范围收敛）

A/B 宿主确认（当前树，`e2e_code_editor_wheel.al` + CodeEditor 按 #171 所述加入
CursorCell 覆写）：加覆写后 wheel-edit 两个断言 FAIL（滚轮停摆）；移除后 4/4 PASS。
两个方向都稳定复现，迭代周期 ~30 秒。

受害范围收敛（字节级 pty 探针 + AL_CO_TRACE + 停摆态 sample）：

- 宿主 fixture 为单协程形态（input/dispatch 全在主协程）。停摆表现是主协程的
  stdin 事件投递永久停摆：滚轮字节到达 pty，但 Terminal 层不再唤醒，app 空转
  timer+RunOnce 但不再渲染/派发；另一形态是输入协程故障经未观察故障通道
  杀死 app，关停清理时以 `TypeError: missing required argument 'this' for
  method 'CursorCell'` 暴露，这是接收者槽位为 void/已损坏的直接证据。
- 调用点在 app.al:888-889：每帧两次动态派发，第一次以 `!= void` 消费结果，第二次
  取值。丢弃/比较路径就是损坏窗口。
- 停摆态 sample（2s）：主线程停在 RunCoroUntilDone → RunEventLoop → kevent 阻塞
  等待，不是空转。stdin 的 kqueue 注册/唤醒丢失，而 "Watchers: [0] fd=0" 显示该 fd
  在向量中在册，两者构成"向量在册、内核过滤缺失"的组合；watchdog 覆盖不到这一点
  （从它的视角一切健康）。
- `GcStrData` 的字符串缓冲全部由 slab 分配（SlabCharAlloc）。三次 [SLABPOP]
  毒值（+1/+9/+2）均为指向已释放字符串或帧缓冲内部的移位 char 指针形态。
- 探测器实战记录：[SLABDBL] 命中（本工单现场二）、[SLABPOP] ×2 命中
  （073828Z/031522Z）、[SLABWILD] 守卫已生效（把 wild-free 转为写者捕获）；
  造成停摆的写者仍未被这四个探测器捕获，说明损坏落在活对象或非 slab 区域。

下一步（收敛路径）：审计 InstCallMethodImm 丢弃路径的返回值 Slot 生命周期
（窗口就是 app.al:888 的 != 比较消费加二次调用的 receiver 重取）。修复后的
验收判据：e2e_code_editor_wheel A/B、场景驱动 8 轮静默、四个探测器零命中。

## 补充现场四（2026-10-13，修复 3b5f6131 之后的 ATUI ut_app 套件：SLABPOP 崩溃 + 上值静默 void 并存）

3b5f6131（闭包上值修复）合入、正例 pin 全绿之后，同一缺陷家族在 ATUI 的
ut_app 套件（多协程：channelSelect 输入协程 × 定时器 × 帧循环；用例内构造
两个 App 实例并注册守卫闭包）中再次暴露，且两种形态在同一帧出现：

1. 静默形态：App.Init 内创建的守卫闭包（捕获声明在前的局部 `sc =
   screen`，随后从另一调用栈经 PushOverlay 调用）在运行期读到 `sc == void`，报
   `TypeError: expected object slot for LoadAttr, got: void`（幻影行号
   ut_lib.al:313:15，该文件仅 167 行，行号表本身也已损坏）。此形态与
   3b5f6131 之前的"大单元编译通过、上值运行期 void"完全同型，说明该修复
   只解决了小编译单元的解析拒绝，没有解决大单元的上值槽位损坏。
2. 崩溃形态：同一守卫闭包内加入一条 `<:` 输出后，进程立即
   SIGSEGV，由 SLABPOP 护栏定性：

```
[CRASH] why: slab pop-linkage bust (stale write into a thread-cache slot)
[SLABPOP] corrupt thread-cache linkage: bucket=4 handedOut=0xc2bb2f110
          newHead=0xc2bb2b60f
[CRASH]  0008: 0x5afec0debaadf00d   ← free-push 金丝雀原样（陷阱页/陈旧槽）
```

   移除 `<:` 后崩溃消失，回到形态 1。说明打印只是把静默损坏放大为可见崩溃，
   本身不是触发源。决定性关键行已内联在本票据中；原始捕获文件不入库。

**事实复现**（ATUI 工作树含 overlay 守卫 WIP 时）：

```bash
cd <ATUI checkout>
AL_MODULE_PATH=native/lib output/bin/al tests/ut/ut_app.al
# → UT-APP-021 处 TypeError（形态 1）；守卫内加一条 <: 即 SIGSEGV（形态 2）
```

这与 12c33e22 的确定性 A/B 互为印证。受害范围是多协程宿主中「跨调用栈延迟
执行的闭包」所持有的上值/局部槽位，说明还存在一个与 InstCallMethodImm
丢弃路径无关的独立写坏源，尚未定位。3b5f6131 的 pre-scan forward-local
集合本身也可能是受害者之一（上值槽位被陈旧写破坏）。

## 2026-10-13 冻结形态的实据（停摆态 sample + 协程追踪）

自建 A/B fixture（fa_ab171_app.al：AbCodeEditor 子类承载触发所需的覆写，
零下游修改）和 pty 探针（fa_ab171_probe.al：字节级输出转储 + 停摆态
sample）。两个脚本均已随 agent/ 资产清理删除，树内守卫
tests/class/test_class_funclocal_method_freevar_call.al 保留常驻：

- 冻结形态：首帧渲染之后，调度器再也没有派发任何协程。主协程停在
  channelSelect 停泊；TimerLoop/InputLoop 的首个切片从未得到调度（其 25ms timer 的
  AddTimer 从未出现）；worker 全部闲置；app 一直挂起直到被 kill（SIGHUP，
  不是自发退出）。
- 停摆态 sample：主线程停在 RunCoroUntilDone → RunEventLoop → kevent
  阻塞等待，不是空转（sample 中密集的 getenv 调用来自本次 AL_EV_DBG 插桩自身
  的每次 pass 裸调，已识别）；`Watchers: [0] fd=0` 显示该 fd 在向量中在册，
  而 kevent 收不到 fd-0 事件，说明 stdin 的注册/唤醒链断裂。
- 两种运行形态共享同一窗口：A 轮表现为停摆，B 轮表现为输入协程故障、
  关停清理时抛 TypeError。窗口位于
  app.al:888-889 的每帧双动态派发（首调结果进 `!=` 比较）之后的
  调度就绪/停泊拆装路径。
- 收敛点：InstCallMethodImm 丢弃路径的返回值 Slot 生命周期损坏，
  波及调度就绪队列和停泊拆装簿记（50045312 的 deferral 窗口邻域），兄弟协程
  的第一个切片因此得不到调度。修复内容是审计该窗口的槽位与簿记；
  验收判据是 A/B 宿主、场景驱动 8 轮静默、四个探测器零命中。
- 本轮已实现的护栏（独立价值）：[SLABWILD] 野指针 Free 守卫、
  [SLABDBL]/[SLABSTALE] 探测器、stdin 注册自愈
  （RegisterStdinWatcherOnLoop 以 watcher 向量为准，标志位失同步时自愈）、
  事件环纳入按需 dump。

## 2026-10-13 关联缺陷（独立登记）：看门狗在模块编译窗口内心跳误判并杀死进程

下游连续四次崩溃（110113T1101-1102Z，SysMon DumpAndAbort，现场无 gc、无
watcher、纯编译期）。原因链：全新 .alc 状态下 FA 启动要重编译全部模块；编译运行在
InstImportModule 的长原生区内，期间没有切片心跳，而 SIGURG 无法中断非解释代码；
心跳停顿检查于是误判，触发 dump+abort；.alc 因此没有写入，每次重启都重新编译，
形成死循环。这与 #171/#141 无关，是独立的鲁棒性缺陷。修复方式是让心跳停顿检查
豁免模块编译窗口（`Compiler::IsCompiling()`，与 pump-resident 豁免同一模式）；
直接验证：全新 .alc 加看门狗 ON，FA 完整启动 exit 0、.alc 正常写入。

## 2026-10-14 注记：ASan 现场排查通道已修复

ASan 构建此前整体不可用，原因是线程退出时 abort：备用信号栈的 `malloc` 不是
mmap 分配，ASan 拆除阶段 `UnsetAlternateSignalStack` 对非 page-aligned 地址
munmap，返回 EINVAL。现已改为 mmap 专属映射，全量重建通过。slab poison-on-free
的写入现场捕获能力随之恢复，本单冻结形态的下一现场可直接用 ASan 版定位写者：
悬垂 upvalue/Slot 的写点会在写入当场报 use-after-poison。

## 2026-10-15 注记：真实宿主中捕获 + 仓库内最小复现 + 统一机制定性

**真实宿主捕获（下游 ATUI 会话，ASan 版）**：`InstForInAdvance` 弹栈销毁容器对象槽，
随后 `GcUnref` 把计数减到零，`CallFinalizer` 读 `obj->attrs` 时命中 Free 路径的毒化
窗口——已释放对象的 finalizer 被再次执行（use-after-poison，READ 8，worker T2；
vm frame=`<app-checkout>` 的 AnsiLexer::Feed coro=3）。证据链完整（ops ring/
gc rounds/event ring），dump 留存于临时目录（不入库）。

**统一机制定性**：对一个已释放的对象再次 `GcUnref` 时，offset-0 处的引用计数
qword 已被 freelist 链接指针覆盖。`fetch_sub` 打在链表指针上，要么静默腐坏
freelist（#141 的 refill 野指针属于此类），要么以一个野值把计数减到零、
触发死对象的 finalizer（本次捕获即如此）。一个"多余递减"的写者就能同时
解释 #141 与 #171 的两种表现。

**仓库内最小复现（新，稳定）**：主协程在 send 循环与 `rx.wait()` 之间插入一条
`print("SENT=400")`，即一段内建函数调用序列。在 `AL_CO_SCHED_STRESS=on` 下，
兄弟协程的字符串拼接行以 `'intrinsic' and 'str' cannot be added` 非确定性失败
（典型 0-6/8）；把 wait 返回值改成赋值接收后 8/8 干净。隔离实验：不含
Widget/方法调用同样失败（对照 7/8），说明触发源不是方法丢弃返回值本身；
协程内拼接（micro1/3）、丢弃 wait（micro7）单独均干净。触发条件是一个组合：
主协程的内建调用序列与兄弟协程的拼接中间态在 stress 微切片下交错，
兄弟协程的操作数槽被写入 intrinsic 类型值。这是跨帧槽写，
形态是 `CurrentStack() = E().frame_->slots` 指错了帧。复现脚本与二分脚本留存于
会话临时区（micro9 为最终形态），修复实现后按命名规范放入 `tests/coroutine/`。

**捕获手段已加固（97bec383）**：`GcUnref`/`CallFinalizer` 入口在排查开关开启时
先探测 Free 路径毒化，命中即受控 bust 并转储完整槽字节；新增跨线程 recent-frees
环，随 crash dump 回放释放时序。下一现场（无论来自下游还是仓库内）将直接给出
写者栈。
