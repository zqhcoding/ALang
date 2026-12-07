# tofix_issue_324: JIT 下标操作数寄存器污染

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_subscript_index_reuse_poison.al 直跑 PASS（JIT/解释器双模式 rc=0））
- **根因**:
  1. `lang/c/jit/trace_compiler_arm64.cc` 的 float 下标路径把元素地址写进 index IR
     寄存器；录制器只拦「第二个 subscript 复用同一 ref」，不拦后续算术/存帧消费，
     循环携带的下标局部被地址值污染后写回帧槽。
  2. int/float 路径只做 `address >= end` 上界检查，回放期负下标落在 begin 以下时
     直接越界读。
  3. x86 float 路径的 listData 空指针守卫在 `EmitPushReg(RAX)` 之前发出，却写入该
     exitId 共享 stub 的 8 字节栈修复，命中时多弹一个从未压入的寄存器。
- **修复**:
  1. 录制器（`trace_recorder.cc/.h`）把 subscript 消费过的 operand ref 登记为
     consumed；`AddNode` 发现后续 IR 节点引用这些 ref 时置位，`RecordInstruction`
     外层包装在返回成功前中止录制（`load_subscript.consumed_operand`）。解释器保持
     完整语义，单 subscript 热循环仍可录制。
  2. arm64 int/float 路径在 begin 指针上补下界检查（`COND_CC`），负下标回放
     side-exit 到解释器。
  3. x86 int/float 路径重写为只用保留 scratch（R10/R11）与地址寄存器，不再覆写
     entity/index operand。float 的 `EmitPushReg(RAX)` 移到全部守卫之前，同一 exitId
     的所有守卫共享一次栈修复；RAX 若被分配给 operand，结束时的 pop 会恢复原值。
  4. x86 两条路径同样补 `address < begin` 的 `JB` 下界守卫。
- **守卫**: `tests/jit/test_subscript_index_reuse_poison.al`（原 RED，转绿）：
  `-j=disable` 与 JIT 输出一致；同 trace 的下标局部自增不再被地址值污染。
- **验证**:
  - release：守卫 JIT / 解释器两种模式 rc=0。
  - release `bash tests/run.sh --fresh --only jit`：三轮 68/68 全绿。
  - ASan（独立 ASan 工作树，增量构建）：同一守卫 rc=0；`test_list_subscript_record.al`、
    `test_guard_cmp_flip_at_record.al`、`test_guard_type_fail.al`、
    `test_inline_threshold_exceed.al` 全 rc=0。
- **跨平台验证**: Windows 构建主机（x64/MSVC，增量构建）：守卫
  `test_subscript_index_reuse_poison.al` PASS、`test_list_subscript_record.al` PASS，
  覆盖 x86-64 后端与 MSVC ABI。Linux 构建主机的 x86_64 腿仍被宿主缺 libssl-dev
  阻塞（configure 在 http 模块失败），与既有环境漂移记录同源，不影响已取得的
  arm64 + Windows x64 证据。
- **验收门槛**: 守卫转绿；jit 类目全绿；负下标回放 JIT 输出与解释器一致。
