# 阶段 8 报告（边界/Fuzz 专项 + 稳定性强化波次）——含蓝军全量审计与验收

> 阶段窗口：2026-10-03 ～ 2026-10-10。范围：边界/fuzz 缺陷批量修复（#124–#162）、
> 稳定性强化第一波（#163–#166，致命×3+高×1）、取证工具与平台面（#168/#169/#170）。
> 本报告按 plan.md §4 产出格式编写，并补记 2026-10-10 蓝军全量审计（阶段 8 及以后
> 单据此前未经蓝军验收——部分"验收"措辞系红方自记，本轮改判/验收并补齐流程欠账）。

## 1. 阶段总结

- **覆盖模块**：协程运行时（channel/记账/调度契约/取消窗口/故障传播/GC 根集）、
  类编译器（裸名解析簇）、解析器与词法器（静默误收/拒收）、内置转换（int/float）、
  VM 内存安全（upvalue/方法分派/栈耗尽）、GC 分配器（refill/trap 取证/驻留池）、
  I/O 与 pty（反压/raw 模式）、watchdog 覆盖面、Windows 可移植性。
- **缺陷数**：致命 3（#163/#164/#165）、高 14（#124–#129/#131/#135/#141/#148/#149–
  #151/#161/#162/#166/#167/#168/#170）、中 12、低 8；新立 #170（蓝军审计发现）。
- **SPEC 同步点**：§2.1（#155）、§4.6.2（#156）、§17.5（#157）、§18.6（#158/#159）、
  §22.5（#161）、§24.7（#152）、§24.3.1（#154）等。
- **SPEC 歧义点**：无新增阻塞项；#160 为误诊撤销（SPEC §7.5.6 嵌套类本受支持）。

## 2. 缺陷清单（按风险降序，节选；完整状态以 summary.md 台账为权威）

| # | 分类 | 风险 | 摘要 | 复现/守卫 |
|---|---|---|---|---|
| 163 | VM 方法分派×闭包 | 致命 | 函数内定义类方法引用外层局部，首次调用 SIGSEGV（五条分派路径不绑定 upvalues） | tests/class/test_class_funclocal_method_freevar_call.al |
| 164 | VM attrs×开放 upvalue | 致命 | FindLoadedName 将 attrs 桶指针交给开放 upvalue，Rehash 后 UAF（#141 写者类） | tests/gc/test_gc_upvalue_module_attrs_dangle.al |
| 165 | 协程 wait 链栈耗尽 | 致命 | 嵌套泵每层 ~90KB 原生帧无记账，~91 层静默 SIGBUS/SIGILL 零取证 | tests/coroutine/test_co_wait_chain_native_stack.al |
| 124–128 | 协程运行时（五单同批） | 高 | channel 交接引用下溢 / GC 根集缺口 / DONE 记账 / 晚到完成 UAF / waitAny worker 竞争 | 见台账行 |
| 129 | 取消时效×原语 | 高 | cancel 窗口丢失 + mutex 死主 + wg.wait nullptr + sc.wait 持锁驱动 | 三守卫见台账 |
| 131 | GC/Upvalue 所有权 | 高 | 取消停泊 + 低阈值压力 MarkProcessOne SIGSEGV 残余 | tests/gc/test_gc_coro_* 双钉 |
| 141 | FA 野写（追猎中） | 高 | slab 共享 freelist 野指针 AV（金丝雀指纹已捕获，独立写者实锤） | FA 驱动已随 agent/ 资产清理删除，记录内嵌 #141 |
| 149–151 | 类编译器裸名解析簇 | 高 | 兄弟分支不可达 / 裸写劫持 / 内置撞名 | 三守卫见台账 |
| 152–153 | 编译器/解析器健壮性 | 高 | 二元链递归爆栈 / 空类名 SEGV | tests/fuzz/ 双守卫 |
| 155–159, 166 | 词法/解析/内置边界 | 中高 | 基数前缀静默零 / AugAssign 静默吞 / CRLF 拒收 / int 环绕 / float 下溢误拒 / 未终结调用静默吞 | tests/fuzz/ + tests/parser/ |
| 161 | 驻留池滞留 | 高 | ≤256B 运行时字符串永久驻留（+47MB/300k 迭代） | tests/gc/test_gc_ex_payload_string_retention.al |
| 162 | stdout 反压 | 高 | 反压尾部字节丢失 + 吞吐塌缩（内核级根因 + 退出冲刷修复） | tests/io/test_stdout_backpressure_pty_reader.al |
| 166 | 解析器静默吞 | 高 | 漏括号调用零诊断静默丢弃（path 测试假绿放大器实证） | tests/parser/test_unterminated_call_silent_drop.al |
| 167 | mutex FIFO 抖动 | 高 | 死主交接概率性越序（既有竞态，守卫常驻看护，open） | test_co_mutex_dead_owner_fifo_breadth.al |
| 168 | slab trap 取证工具 | 高 | 陷阱页节点经 cache pop 分发只读内存（工具自身缺陷阻断 #141 soak） | tests/gc/test_gc_slab_trap_churn.al（TRAP=1） |
| 170 | Windows 构建断裂 | 高 | 波次三处 POSIX 专属代码致 MSVC 三连断 | win-host build.ps1 即守卫 |

## 3. 测试用例集合（阶段 8 落盘守卫/钉）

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
- tests/parser/：test_unterminated_call_silent_drop（+ 连带修复 path 两测试假绿）
- tests/io/ + tests/pty/ + tests/watchdog/ + tests/module/ + tests/http/：
  test_stdout_backpressure_pty_reader、test_pty_rawmode_iexten_vlnext、
  test_watchdog_fault_unobserved_visible、test_watchdog_pool_wait_kill、
  test_module_name_attr_collision_scope、test_http_post_streaming_gc_churn

## 4. 蓝军审计与验收（2026-10-10，本轮补做）

### 4.1 范围与结论

阶段 8 全部单据（#124–#170）+ 前期批次抽查。执行：macOS arm64 本机（HEAD `ce7def03`
→ `1ff8d2f`）+ win-host 实机（Win11/MSVC）。**通过 33 张、改判 open 5 张（平台受限待实机）、
维持 open 3 张、新立 1 张（#170）**。逐单 verdict 见 summary.md 台账与 tofix 档案。

- **验收通过**：#124–#132、#135–#136、#139、#140（macOS 面）、#142–#143、
  #144–#145、#149–#151、#152–#153、#155–#159、#161–#166、#168–#169、#170。
- **改判 open（用户裁定：平台受限单实机复核后才验收）**：#133（ConPTY DA1，待 win-host W5）、
  #134（ConPTY 丢键，待 win-host W6）、#137（TSan 需 Linux x86_64，本会话无 Linux）、
  #138（Windows attrib 对照，待 win-host W4）、#148（单 worker 轮，待 win-host W3）。
  #133 的 tofix_issue_133_resolved.md 已回退更名 tofix_issue_133.md。
- **维持 open**：#141（FA 野写追猎）、#146（trim 能力缺口）、#167（mutex FIFO 既有竞态）。

### 4.2 对抗性探针（蓝军独立验证，均通过）

- #155：六非法形态（0x/0b/0o/1e/0xFF_/123abc/1excel）全 rc=1 带引导；合法形态
  （0x1F/1e5/1e-3）不受扰；SPEC §2.1 核实 0b/0o/1_000 本属非法形态。
- #156：白名单边界——嵌套下标 `a[0][0] += 5`、混合 `d["x"][0] += 1`、属性 `c.y += 3`、
  call 属性 `f().y` 链全通过；`1 += 2` 编译错误且副作用先行被消除。
- #157：CRLF 文件路径 rc=0 输出正确；孤立 CR 报 `\x0d` 可检索。
- #158/#159：INT64±1 与 16 进制边界、1e-400→0、5e-324 次正规保真、1e309 ValueError。
- #165：**机制澄清**——深度记账对象为每线程真嵌套泵深度（栈消耗的真实来源），非链深度：
  单 worker 63/65 边界精确生效；`AL_CO_WAIT_CHAIN_DEPTH=10/200` 双模式有效；
  并行模式链深 150 完成（多 worker 分摊嵌套）、D5000 触发可捕获 RuntimeError。
  行为与修复记录一致，非缺陷。
- #166：合法续行形态（逗号行尾续行/括号新行/跨行二元）不误伤；path 假绿修复生效。
- #163/#164：双实例方法闭包隔离、生成器方法自由变量、Rehash 压力面（全量套件）。

### 4.3 门禁（HEAD `1ff8d2f`）

- **macOS 全量**：主轮 **1130/1130** + 单 worker **1114/1114** + stress **247/247** 全绿
  （含 ut 全部、SPEC、mem_suite 29/29、cache 套件）。审计会话曾因并发构建伪影出现
  `ut/http_serve` 链接失败（build/lib 缺失），全量重建后断点续跑复验 PASS——非代码缺陷。
- **benchmark**（--al-only --c-only）：class_instantiate 491（基线 489）、method_dispatch 22（20）、
  closure_capture 212（215）、gc_pause 103（101）、char_at 1217（1247）、conv_int_str 107——
  均在 2026-10-10 基线带内，无回归；perf 提交 `6237d280` 复核通过。
- **win-host 实机**：build.ps1 对 `ce7def03` 三连断（C2065/C3861/C2039/LNK2019）→ `1ff8d2f`
  修复后 RC=0；全量 run.ps1 套件结果补记于 §4.5。
- **前期抽查（×3 模式）**：#90 TLS 三态、#91 主协程 mutex、#107 park-registry、
  #114 yieldpark wedge、#118 co-kwargs 四守卫（.expected 负向形态）、#122 if-return-try——全部通过。

### 4.4 新立问题单

- **#170**（高，portability）：波次三处 POSIX 专属代码致 MSVC 构建断裂——#162 修复的
  `RestoreStdoutAtExit`（fcntl/write 无守卫）、#165 修复的 `RegisterSignalAltStack` 调用点
  （crash_stack.h Windows 全空无桩）、slab 取证对 `CrashDumpMemory` 的引用（crash_dump.cc
  Windows 桩缺）。修复 `1ff8d2f`（蓝军 W1 步骤发现，红蓝兼任），win-host 构建 RC=0 + macOS 套件绿。

### 4.5 win-host 实机专项结果（2026-10-10 会话补记）

- **W1 构建**：`ce7def03` build.ps1 三连断（C2065/C3861/C2039/LNK2019）→ `1ff8d2f` 后
  RC=0（al.exe + modules）。
- **W2 全量套件**（`tests/run.ps1 -fresh`，三轮 main 1130 / single 1114 / stress 247）：
  EXITCODE=1，失败集六项——`fs_finalize`（mem_suite 单例 + 同名 UT，FAIL_CRASH
  0xC0000409）、`test_gc_slab_trap_churn`（TRAP=1 AV）、`test_stdout_backpressure_pty_reader`
  （两轮）、`test_watchdog_pool_wait_kill`（POSIX `sleep` 缺失）、`test_co_state_pins`
  （stress 偶发）。**六项全部为 Windows 面首次运行**（历史 Windows 轮均为聚焦类别）。
  立单三张：**#171**（fs_finalize fail-fast，中高）、**#172**（TRAP=1 金丝雀捕获真实槽位
  覆写 +24=...f0d2 后 AV——与 #141 野写追猎同族候选；#168 macOS 验收不受影响）、
  **#173**（测试可移植性三处：sleep 命令/反压守卫未定标/stress flake——测试体缺陷）。
- **W3（#148）**：单 worker 轮在 W2 三轮全绿（修复前 win-host 5/5 确定性失败）→ **resolved**。
- **W4（#138）**：attrib +h 对照探针 PASS（hidden=true/system=false、scandir 携带标志、
  normal 对照 false）→ **resolved**。
- **W5（#133）**：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿 → **resolved**。
- **W6（#134）**：driver_repaint.al 单轮 0/46 不复现（repaint 0/16、burst 0/8、resize 0/8、
  early 0/14）——与"负载/时序相关，无法内树确定性复现"定性一致，单轮不能确证也不能
  否证 → **open 维持**，定论待下游 FA harness 会话。
- **W7（#140）**：Windows 三轮 PASS → 验收闭环（此前已按 macOS 面验收）。

## 5. 遗留疑问 & SPEC 歧义点

- #141 野写追猎：金丝雀指纹已捕获（毒值 Free 指纹），独立写者实锤，待 TRAP soak 定向定位；
  **#172 在 Windows churn 面捕获第二处覆写——两个捕获点合并甄别**。
- #167 mutex FIFO：三方同窗二分证实既有竞态，需带 tid 取证定位乱序消费点。
- #137：TSan 面需 Linux x86_64 实机会话（build.sh -T 平台守卫正确）。
- #171/#172/#173：Windows 专项调试会话（WinDbg fail-fast 断点 + trap 机制甄别 +
  测试可移植化）为下次跨平台窗口的固定议程。
- 流程欠账已补齐：summary.md 台账补 #124–#133/#146 缺行、tofix 档案补建 24 张、
  issue 文件状态行全量对齐、issue_168 crash 附件清理（#141 两份保留，仍 open）。

## 6. 是否进入阶段 9

**建议进入。** 阶段 8 修复面经全量门禁与对抗探针验证收敛（macOS 三轮全绿 +
benchmark 带内；win-host 构建过 + W2 门禁失败面全部立单定性）。携带项：#141/#167/
#171/#172/#173 五个 open 缺陷 + #134/#137 两个待定论单 + Linux TSan 会话。
