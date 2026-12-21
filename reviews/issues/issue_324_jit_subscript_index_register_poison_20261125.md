# Issue #324: [jit/arm64·高] list 下标解锁后，循环携带的下标局部被 float 下标路径污染（编译器错编）

- **分类**: JIT 轨迹编译 / `CompileLoadSubscriptFloat` 寄存器复用（arm64 后端）
- **风险**: 高。常见数值循环形态（float 列表 + 变量下标 + 下标随后自增/自减）被错编：`idx` 局部被写入地址量级的无效数值，程序带着指针量级的索引崩溃，或静默产生错误值；解释器参考输出正确。JIT 默认开启，属正确性回归。
- **日期**: 2026-11-25（审计方审计 `c8d410333`/`3058927e1` 时发现）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_324_resolved.md`）。原状态记录：tofix（2026-11-27，待审计方验收；x86 实机复跑待补）

## 现象（实测，release 与 ASan 构建一致）

函数帧热循环：slot-mode float 列表、循环携带局部 `idx` 作下标、循环体随后
`idx = idx + 1`。`-j=disable` 输出 `543920`；默认（JIT）抛
`IndexError: list index out of bounds: 53565677577`（指针量级，且每次取值不同，即 ASLR（地址空间布局随机化）所致）。
下标全程为正且始终在列表范围内，排除负索引回绕解释。

## 复现测试用例

- `tests/jit/test_subscript_index_reuse_poison.al`，即守卫用例，固定"JIT 输出 == 解释器
  参考值"契约，当前预期失败（红）：rc=1，IndexError 指针量级索引。
- 手工最小形态：Build(1100) float 列表 + `while i<1040 { s += lst[idx]; idx = idx + 1; i += 1 }`。

## 源码证据与根因方向

- `--jit-dump` Trace IR：`[11] LOAD_SUBSCRIPT_FLOAT a=p(8) b=i(10)`，随后 `idx+1`
  消费的仍是同一 v(10)（`GetOrCreateLocalRef` 按 (var,type) memo，同 trace 内共享
  IR ref/寄存器）。
- `lang/c/jit/trace_compiler_arm64.cc:1441` `EmitAddRegReg(indexReg, X16, entityReg)`
  ：float 路径把元素地址写进 index IR ref 的寄存器。注释「the index's last use
  is the mul below, so its register is dead from there on」不成立：录制器无法保证
  该 ref 在 trace 内无后续消费者（`trace_recorder.cc` 的
  `subscriptOperandRefs_` 只拦"后一个 subscript 复用"，不拦算术或存帧消费）。
- 随后 `CompileStoreLocal`（IR_STORE_LOCAL，x86 同理，trace_compiler.cc:1956-1972
  路径）从被污染的寄存器写回帧槽，下一迭代的解释器执行或再录制就会读到地址位数值。
- 连带问题一：arm64/x86 的 int 路径同样以 `entityReg` 作 scratch（同一注释族），实体 IR
  ref 的其它后续消费者（如同 trace 内第二个 LOAD_ATTR 或字典下标使用同一对象 ref）存在
  同类污染风险；`.jitoff` 常量下标形态不受影响，因为常量 IR 不回写帧槽。这正是开发方守卫
  `test_list_subscript_record.al` 全部使用 `lst[0]/lst[1]` 常量、漏检变量下标的原因。
- 连带问题二（下界缺失）：边界守卫只做 `addr >= end`（无符号比较），不校验
  `addr >= begin`。录制时的采样下标全部非负，回放遇到运行期负下标（解释器语义为末尾
  回绕，slice.cc:1354）时，`begin-8k < end` 直接通过守卫，于是越界读取缓冲区下方的内存；
  若读到的原始位在 NaN-box 编码下高 16 位小于 0xFFF0，就被当作 float 静默累加出错值。
  复现形态：长列表，递减下标跨过 0（与本单探针同族；值差异可被 tag-guard 拦住，所以
  列为下界缺失的证据而非独立崩溃）。
- 连带问题三（x86 专属，待 Linux 实机）：`CompileLoadSubscriptFloat` 的 listData 空
  守卫在 `EmitPushReg(RAX)` 之前发出，但 `exitStackFixup_[node.exitId] = 8`
  （trace_compiler.cc:1972）作用于该 exitId 共享的 side-exit stub。listData
  守卫命中时，stub 弹掉一次从未压入的 RAX，寄存器恢复序列错位 8 字节。

## 修复方向建议（审计方不改实现，附候选）

1. 最小正确修：录制器把"被 subscript 消费的 operand ref"登记为全局
   consumed-ref 集，任何后续 IR 节点（算术、存储、属性）一旦引用即 `Abort`
   （解释器保持语义正确，热循环形态仍可编译）；或
2. 后端修：元素地址改用非 IR 分配的 scratch（arm64 需与类型守卫 scratch 解耦，
   即 #295 修复方向的反向再平衡）；这一两难恰好说明方向 1 更稳；
3. 边界守卫补下界：`addr < begin` 时也触发 side-exit（一次 `cmp begin` 即可），
   并把守卫移到写回之前，覆盖负下标回放形态；
4. x86 float：listData 守卫改用独立 exitId（共享 stub 前先 push，或 push 后统一
   检查）。

验收标准：红守卫转绿；jit 类目全绿（含 .jitdump 标记）；负下标回放形态下
JIT 输出与解释器一致；Linux x86_64 复跑同一守卫（含连带问题三的实机判定）。

## 跨平台验证注记（2026-11-25 审计方）

Linux 构建主机当日全量 configure 断裂（宿主缺 libssl-dev，与 #320 环境漂移
记录同源），x86_64 守卫复跑与连带问题三（listData-guard 前置压栈与共享 stub
栈修复错位）的实机判定顺延至宿主环境修复；本机 `--jit-dump` 已确证 arm64 后端
污染形态。arm64 的证据不依赖这条验证线。
