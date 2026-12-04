# 阶段 8 报告（边界/fuzz 专项 + 稳定性强化波次，含审计方全量审计与验收）

> 阶段窗口：2026-10-03 ～ 2026-10-10。范围：边界/fuzz 缺陷批量修复（#124–#162）、
> 稳定性强化第一波（#163–#166，致命×3+高×1）、排查工具与平台相关工作（#168/#169/#170）。
> 本报告按 README.md §4 产出格式编写，并补记 2026-10-10 审计方全量审计。阶段 8 及以后的
> 单据此前没有经过审计方验收，部分"验收"措辞是开发方自记；本轮完成改判与验收，并补齐流程上缺的步骤。

## 1. 阶段总结

- **覆盖模块**：协程运行时（channel/记账/调度契约/取消窗口/故障传播/GC 根集）、
  类编译器（裸名解析一类问题）、解析器与词法器（静默误收/拒收）、内置转换（int/float）、
  VM 内存安全（upvalue/方法分派/栈耗尽）、GC 分配器（refill/trap 排查工具/驻留池）、
  I/O 与 pty（反压/raw 模式）、watchdog 的覆盖范围、Windows 可移植性。
- **缺陷数**：致命 3（#163/#164/#165）、高 14（#124–#129/#131/#135/#141/#148/#149–
  #151/#161/#162/#166/#167/#168/#170）、中 12、低 8；新立 #170（审计方审计发现）。
- **SPEC 同步点**：§2.1（#155）、§4.6.2（#156）、§17.5（#157）、§18.6（#158/#159）、
  §22.5（#161）、§24.7（#152）、§24.3.1（#154）等。
- **SPEC 歧义点**：无新增阻塞项；#160 为误诊撤销（SPEC §7.5.6 嵌套类本受支持）。

## 2. 缺陷清单（按风险降序，节选；完整状态以 summary.md 台账为权威）

| # | 分类 | 风险 | 摘要 | 复现/守卫 |
|---|---|---|---|---|
| 163 | VM 方法分派×闭包 | 致命 | 函数内定义的类方法引用外层局部变量，首次调用即 SIGSEGV：五条分派路径都没有绑定 upvalues | tests/class/test_class_funclocal_method_freevar_call.al |
| 164 | VM attrs×开放 upvalue | 致命 | FindLoadedName 把 attrs 桶指针交给开放的 upvalue，Rehash 之后成为 UAF（释放后使用，use-after-free）；与 #141 属同类写者问题 | tests/gc/test_gc_upvalue_module_attrs_dangle.al |
| 165 | 协程 wait 链栈耗尽 | 致命 | 嵌套泵每层消耗 ~90KB 原生栈帧且没有记账，到 ~91 层时静默触发 SIGBUS/SIGILL，不留任何现场信息 | tests/coroutine/test_co_wait_chain_native_stack.al |
| 124–128 | 协程运行时（五张单同批） | 高 | channel 交接时引用计数下溢；GC 根集有缺口；DONE 状态记账错误；迟到的完成通知造成 UAF；waitAny 的 worker 之间存在竞争 | 见台账行 |
| 129 | 取消时效×原语 | 高 | cancel 通知在窗口期丢失；mutex 持有协程终止后交接异常；wg.wait 传入 nullptr；sc.wait 在持锁状态下驱动等待者 | 三守卫见台账 |
| 131 | GC/Upvalue 所有权 | 高 | 取消后协程停泊路径上的所有权问题；低触发阈值加压时 MarkProcessOne 仍有 SIGSEGV 残余 | tests/gc/test_gc_coro_* 两个固化的回归用例 |
| 141 | FA 野写（追查中） | 高 | slab 共享空闲链表（freelist）上的野指针导致 AV（内存访问违例）；金丝雀指纹已捕获，确认存在独立写者 | FA 侧驱动已随 agent/ 资产清理删除，记录内嵌在 #141 |
| 149–151 | 类编译器裸名解析一类 | 高 | 多继承兄弟分支的方法不可达；裸名赋值劫持同名成员的读取；类成员与内置名撞名 | 三守卫见台账 |
| 152–153 | 编译器/解析器健壮性 | 高 | 二元运算符长链递归导致爆栈；空类名导致 SEGV | tests/fuzz/ 两个守卫 |
| 155–159, 166 | 词法/解析/内置边界 | 中高 | 非法基数前缀字面量被静默按零处理；AugAssign 非法目标被静默丢弃；CRLF 文件被拒收；int 转换环绕；float 下溢被误拒；未闭合的调用被静默丢弃 | tests/fuzz/ + tests/parser/ |
| 161 | 驻留池占用不释放 | 高 | ≤256B 的运行时字符串永久留在驻留池（300k 迭代 +47MB） | tests/gc/test_gc_ex_payload_string_retention.al |
| 162 | stdout 反压 | 高 | 反压时尾部字节丢失，吞吐大幅下降；根因在内核层，修复为退出时冲刷缓冲 | tests/io/test_stdout_backpressure_pty_reader.al |
| 166 | 解析器静默丢语句 | 高 | 缺右括号的调用没有任何诊断就被丢弃；该缺陷曾放大 path 用例的假绿现象，修复后已消除 | tests/parser/test_unterminated_call_silent_drop.al |
| 167 | mutex FIFO 抖动 | 高 | 持有者终止后的锁交接顺序概率性错乱（既有竞态；守卫用例常驻看护；状态 open） | test_co_mutex_dead_owner_fifo_breadth.al |
| 168 | slab trap 排查工具 | 高 | 位于只读内存的陷阱页节点被经由 cache pop 分发出去；工具自身这个缺陷阻塞了 #141 的 soak（长时间持续运行）复现 | tests/gc/test_gc_slab_trap_churn.al（TRAP=1） |
| 170 | Windows 构建断裂 | 高 | 本波次三处 POSIX 专属代码导致 MSVC 构建连续失败 | win-host build.ps1 即守卫 |

## 3. 测试用例集合（阶段 8 新增入库的守卫与看护用例）

- tests/coroutine/：test_co_channel_rendezvous_object、test_co_channel_select_object_handoff、
  test_co_mn_gc_result_waiters、test_co_mn_gc_assist_drive、test_co_stdin_cancel_parked(_child)、
  test_co_os_cancel_late_delivery、test_co_waitany_* ×3、test_co_cancel_park_window_race、
  test_co_mutex_owner_fault_waiters、test_co_scope_run_during_wait、test_co_fault_result_typed_attrs、
  test_co_waitall_worker_park_observer、test_co_wait_chain_native_stack、
  test_co_mutex_dead_owner_fifo_breadth（#167 常驻看护）
- tests/class/：test_class_barename_method_call_direct_arg、test_class_forvar_shadow_attr_read、
  test_class_mi_sibling_bare_call、test_class_bare_write_member_read_shadow、
  test_class_builtin_name_collision_read、test_class_funclocal_method_freevar_call
- tests/fuzz/：test_radix_prefix_silent_zero、test_augassign_invalid_target_silent、
  test_crlf_source_eval_parse、test_int_str_int64_wrap、test_float_str_underflow_reject、
  test_binop_chain_eval_crash、test_class_anon_name_parse_segv
- tests/gc/：test_gc_ex_payload_string_retention、test_gc_slab_trap_churn、
  test_gc_slab_refill_churn、test_gc_upvalue_module_attrs_dangle
- tests/parser/：test_unterminated_call_silent_drop（同时连带修复了 path 两个测试的假绿）
- tests/io/ + tests/pty/ + tests/watchdog/ + tests/module/ + tests/http/：
  test_stdout_backpressure_pty_reader、test_pty_rawmode_iexten_vlnext、
  test_watchdog_fault_unobserved_visible、test_watchdog_pool_wait_kill、
  test_module_name_attr_collision_scope、test_http_post_streaming_gc_churn

## 4. 审计方审计与验收（2026-10-10，本轮补做）

### 4.1 范围与结论

阶段 8 全部单据（#124–#170），另对前期批次做了抽查。执行环境：macOS arm64 本机（HEAD `ce7def03`
→ `1ff8d2f`）与 win-host 实机（Win11/MSVC）。结果：通过 33 张，改判 open 5 张（平台受限，
待实机复核），维持 open 3 张，新立 1 张（#170）。逐单结论见 summary.md 台账与 tofix 档案。

- **验收通过**：#124–#132、#135–#136、#139、#140（macOS 平台）、#142–#143、
  #144–#145、#149–#151、#152–#153、#155–#159、#161–#166、#168–#169、#170。
- **改判 open（用户裁定：平台受限单须实机复核后才验收）**：#133（ConPTY DA1，待 win-host W5）、
  #134（ConPTY 丢键，待 win-host W6）、#137（TSan 需 Linux x86_64，本会话环境没有 Linux）、
  #138（Windows attrib 对照，待 win-host W4）、#148（单 worker 轮，待 win-host W3）。
  #133 的 tofix_issue_133_resolved.md 已回退更名为 tofix_issue_133.md。
- **维持 open**：#141（FA 野写追查中）、#146（trim 能力缺口）、#167（mutex FIFO 既有竞态）。

### 4.2 对抗性探针（审计方独立验证，均通过）

- #155：六种非法形态（0x/0b/0o/1e/0xFF_/123abc/1excel）全部返回 rc=1 并带引导提示；合法形态
  （0x1F/1e5/1e-3）不受影响；已核对 SPEC §2.1，0b/0o/1_000 本来就在非法形态之列。
- #156：白名单边界用例：嵌套下标 `a[0][0] += 5`、混合 `d["x"][0] += 1`、属性 `c.y += 3`、
  call 结果属性链 `f().y` 全部通过；`1 += 2` 报编译错误，且副作用已被先行消除。
- #157：CRLF 文件路径下 rc=0 且输出正确；孤立 CR 的报错里带有可检索的 `\x0d`。
- #158/#159：INT64±1 与 16 进制边界、1e-400→0、5e-324 次正规数值保真、1e309 报 ValueError。
- #165：机制澄清：记账的深度是每个线程真实的嵌套泵深度（栈消耗的真实来源），不是链的深度：
  单 worker 下 63/65 边界精确生效；`AL_CO_WAIT_CHAIN_DEPTH=10/200` 在两种模式下都有效；
  并行模式链深 150 可以完成（多个 worker 分摊了嵌套深度），D5000 会触发可捕获的 RuntimeError。
  行为与修复记录一致，不是缺陷。
- #166：合法续行形态（逗号结尾续行/括号换行/跨行二元运算）不会被误伤；path 假绿问题的修复已生效。
- #163/#164：两个实例的方法闭包相互隔离、生成器方法中的自由变量、Rehash 压力用例（经全量套件验证）。

### 4.3 门禁（HEAD `1ff8d2f`）

- **macOS 全量**：主轮 1130/1130、单 worker 1114/1114、stress 247/247 全部通过
  （含全部 ut、SPEC、mem_suite 29/29、cache 套件）。审计会话曾因并发构建造成的
  环境假象出现 `ut/http_serve` 链接失败（build/lib 缺失），全量重建后从断点续跑复验为
  PASS，不是代码缺陷。
- **benchmark**（--al-only --c-only）：class_instantiate 491（基线 489）、method_dispatch 22（20）、
  closure_capture 212（215）、gc_pause 103（101）、char_at 1217（1247）、conv_int_str 107，
  均在 2026-10-10 的基线区间内，无回归。perf 提交 `6237d280` 复核通过。
- **win-host 实机**：`ce7def03` 上 build.ps1 连续失败（C2065/C3861/C2039/LNK2019），
  `1ff8d2f` 修复后 RC=0；全量 run.ps1 套件结果补记于 §4.5。
- **前期抽查（×3 模式）**：#90 TLS 三态、#91 主协程 mutex、#107 park-registry、
  #114 yieldpark wedge（挂起后不自愈）、#118 co-kwargs 的四个守卫（.expected 负向形态）、
  #122 if-return-try，全部通过。

### 4.4 新立问题单

- **#170**（高，portability）：本波次三处 POSIX 专属代码导致 MSVC 构建断裂：#162 修复引入的
  `RestoreStdoutAtExit`（fcntl/write 没有平台保护宏）、#165 修复引入的 `RegisterSignalAltStack`
  调用点（crash_stack.h 在 Windows 下整段为空且没有桩函数）、slab 排查代码对 `CrashDumpMemory`
  的引用（crash_dump.cc 缺 Windows 桩）。修复提交 `1ff8d2f`：审计方在 W1 步骤发现此问题，
  由审计方兼任开发方完成修复。win-host 构建 RC=0，macOS 套件通过。

### 4.5 win-host 实机专项结果（2026-10-10 会话补记）

- **W1 构建**：`ce7def03` 上 build.ps1 连续失败（C2065/C3861/C2039/LNK2019），到 `1ff8d2f` 后
  RC=0（al.exe + modules）。
- **W2 全量套件**（`tests/run.ps1 -fresh`，三轮 main 1130 / single 1114 / stress 247）：
  EXITCODE=1，失败集共六项：`fs_finalize`（mem_suite 单例与同名 UT，FAIL_CRASH
  0xC0000409）、`test_gc_slab_trap_churn`（TRAP=1 下 AV）、`test_stdout_backpressure_pty_reader`
  （两轮都失败）、`test_watchdog_pool_wait_kill`（POSIX `sleep` 命令缺失）、`test_co_state_pins`
  （stress 轮偶发）。这六项全部是 Windows 平台上的首次运行，历史 Windows 轮只跑过聚焦类别。
  立单三张：**#171**（fs_finalize fail-fast，中高）、**#172**（TRAP=1 下金丝雀捕获到真实槽位
  被覆写，偏移 +24=...f0d2，随后 AV；是 #141 野写问题的同族候选；不影响 #168 的 macOS 验收）、
  **#173**（测试可移植性三处：sleep 命令缺失、反压守卫阈值未标定、stress 用例偶发失败，均属测试自身的缺陷）。
- **W3（#148）**：单 worker 轮在 W2 三轮全部通过（修复前 win-host 上 5/5 确定性失败）→ resolved。
- **W4（#138）**：attrib +h 对照探针 PASS（hidden=true/system=false、scandir 能返回文件属性标志、
  normal 对照为 false）→ resolved。
- **W5（#133）**：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿 → resolved。
- **W6（#134）**：driver_repaint.al 单轮 0/46 不复现（repaint 0/16、burst 0/8、resize 0/8、
  early 0/14），与该单"与负载/时序相关，无法在仓库内确定性复现"的定性一致。单轮结果
  既不能确证也不能否证 → 维持 open，最终定论等下游 FA harness 会话。
- **W7（#140）**：Windows 三轮 PASS，验收完成（此前已按 macOS 平台验收）。

## 5. 遗留疑问 & SPEC 歧义点

- #141 野写追查：金丝雀指纹已捕获（毒值 Free 的指纹），已确认存在独立写者，待 TRAP soak
  定向定位。#172 在 Windows 的 churn（反复创建并丢弃对象）负载下捕获到第二处覆写，
  两个捕获点需要合并甄别。
- #167 mutex FIFO：三方同窗竞争，经二分法证实是既有竞态；需要带 tid 的现场排查信息来
  定位乱序的消费点。
- #137：TSan 验证需要 Linux x86_64 实机会话（build.sh 对 -T 的平台检查是正确的）。
- #171/#172/#173：Windows 专项调试会话（WinDbg 的 fail-fast 断点、trap 机制甄别、
  测试可移植化改造）是下一个跨平台会话窗口的固定议程。
- 流程上欠缺的步骤已补齐：summary.md 台账补上 #124–#133/#146 的缺行，tofix 档案补建 24 张，
  issue 文件的状态行全量对齐，issue_168 的 crash 附件已清理（#141 的两份保留，状态仍为 open）。

## 6. 是否进入阶段 9

建议进入。阶段 8 的修复经全量门禁与对抗性探针验证后已经收敛：macOS 三轮全绿，
benchmark 在基线区间内；win-host 构建通过，W2 门禁的全部失败项都已立单定性。
携带项：#141/#167/#171/#172/#173 五个 open 缺陷，#134/#137 两个待定论的单，
以及 Linux TSan 会话。
