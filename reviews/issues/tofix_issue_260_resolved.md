# tofix_issue_260 — x86-64 JIT 下标/if-else trace 家族三类误编译

- **状态**: tofix（2026-11-04 修复已合入主线，Ubuntu 主机 x86-64 已验证；Windows 主机 MSVC 验证进行中）
- **登记日期**: 2026-11-04
- **关联**: `issue_260_jit_x86_str_subscript_else_compare_20261104.md`；
  守卫 `tests/jit/test_str_subscript_trace.al`、`test_subscript_dict_trace.al`、
  `test_if_else_trace.al`

## 根因（三处独立缺陷，全部 x86-64 后端专属，arm64 同一代码全部通过）

1. **GUARD_CMP 对 IR_PTR/IR_BOOL 不生成比较**（`trace_compiler.cc` CompileGuardCmp）：
   只处理 `IR_INT`/`IR_FLOAT`，字符串相等 guard（recorder 对下标字符与 intern
   常量发 IR_PTR 操作数）与 bool guard 两者皆落空。裸 `Jcc` 读到的是陈旧标志位，
   恰好是 borrow-slot 存储的 `or` 指令留下的 ZF=0，guard **永不触发**，else 分支
   内层比较 99% 误判假（sumZ=41/4000 静默错值）。arm64 侧一直有
   `IR_INT || IR_BOOL || IR_PTR` 分支（`trace_compiler_arm64.cc:1077`），平台差异
   的表现与原工单里的预判一致。
2. **loop-tick 慢路径读陈旧标志位的分支**：tick helper 返回值在 R11，但栈回调和弹栈之间
   没有任何保留标志位的指令。栈调整的 `ADD` 始终把 ZF 置 0，`JNE` **无条件 taken**，
   tick 检查每次都走 yield 出口（解释一轮再重入）。补 `EmitTestRegReg(R11,R11)`
   （arm64 为 `EmitCmpRegImm(X17,0)` 后 `Bcond`）。
3. **Win64 dict 下标装载读 status 槽**：helper 结果暂存 `[rsp+0]`、status 在
   `[rsp+0x20]`；回收 0x28 + 九次弹栈后暂存槽位于 `rsp-112`，而读取写死
   `rsp-80` = **status 槽**（0 + 陈旧字节当 int），产生静默错值（Windows 主机 MSVC 独有，
   Ubuntu 主机 SysV 布局两槽同址恰好正确）。读偏移按 `_WIN32` 分流。
4. **dict 下标 helper 实参无碰撞暂存（Windows 主机隔离探针追加）**：字符串下标路径用
   push 槽回读（PushSlotOff）布置实参，dict load/store 却直读寄存器。当
   key/value 源恰在被前序实参 mov 覆写的寄存器里（Win64 池小，`j*2` 常驻
   RCX，被 `RCX=entity` 覆写），**dict 实体指针被当 value 存入**（实测
   d[1..19] 全等于 dict 自身地址 0x2252E1A2550，len=20 键全在）。修复 =
   dict load/store 两侧镜像字符串路径的 push 槽暂存（`PushedRegSlotOffset`
   提升为文件静态助手，双 ABI）。此缺陷自 `3b095e87`（dict-subscript traces）
   起潜伏，此前被缺陷 3 的 load 坏值掩盖（错误总和不炸 KeyError）。
5. **taken-branch 比较的认领被解释器误杀（Windows 主机 .jitdump 零 IR，结构性）**：
   recorder 认领 taken-branch 的比较跳转后（guard 反转 + expectedNextPc=
   跳转目标，`trace_recorder.cc:1843` 注释即此设计），解释器继续执行同一条
   比较指令时 `jitRecording_` 仍为 true，`fused.cc` 两处「未认领却跳转」
   防御 abort 把**自己刚认领的分支**当成不可录制形状，录制终止，循环被 ban。
   此前三平台测试通过全靠**相位运气**：热点阈值恰好落在 fall-through 迭代。Windows 主机的
   计数相位落在 j=0（第一次迭代即 taken），双循环全灭 ban；Ubuntu 主机/arm64 相位落
   在 j==3 的 fall-through，内层成功。修复 = 分派层记录当前指令是否被
   recorder 认领（`vm_exec.h jitRecInstClaimed_`，slice.cc 记录 hook 设置），
   两处 fused abort 检查该标志位后放行认领分支。

if-else 形状在 Windows 主机矩阵零 dump 的现象即缺陷 5（非矩阵抖动：套件 `.jitdump` 模式
三轮稳定复现，`--jit-dump` 零 IR + JITSTATS `unspecified=2` 双 ban）。

## 修复

`lang/c/jit/trace_compiler.cc`：CompileGuardCmp 增 `IR_PTR || IR_BOOL` 分支走
`EmitCmpRegReg`（arm64 镜像）；tick 慢路径 Jcc 前补 test；dict 装载 Win64 读
`rsp-112`（注释写明两平台布局差异）；dict load/store 实参改 push 槽暂存
（`PushedRegSlotOffset(reg, scratch)` 助手，字符串路径 lambda 归并复用）。

## 验证

- Ubuntu 主机（x86-64 gcc）：修复前 `test_str_subscript_trace.al` 3/3 确定性 rc=1，
  修复后 rc=0；`test_subscript_dict_trace.al`、`test_if_else_trace.al` rc=0；
  `-j=disable` 解释器对照 rc=0；jit 类目 `--only jit` 65/65 ×3 轮全部通过（两轮补丁
  各自验证）。
- 本机 arm64：jit 类目 65/65 ×3 轮（后端未动，无回归）；JITSTATS 健康形态
  （内层 compileOk、外层 jump.2 设计性 abort）与 Ubuntu 主机一致。
- Windows 主机（x86-64 MSVC）：隔离探针矩阵：store-only（修复前 bad=37029，修复后
  ok）、load-only ok、dict/str/if-else 三守卫直跑全部通过；**jit 类目套件
  65/65 全部通过（含此前 .jitdump 零 IR 的两测试）**。
- benchmark：本机 M4 当日被并行会话负载污染（负载均值 6+，pty 套件在跑），
  基准数字不可判读；改动范围为 x86 后端 + tick 慢路径单指令 + dict 实参布置 +
  录制认领标志位（bool），arm64 代码生成完全未触碰。收尾阶段在静默窗口复测，
  结果确认落在基线区间内。
