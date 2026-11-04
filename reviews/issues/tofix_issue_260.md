# tofix_issue_260 — x86-64 JIT 下标/if-else trace 家族三面误编译

- **状态**: tofix（2026-11-04 修复落树，ub x86-64 已验证；w2 MSVC 验证进行中）
- **登记日期**: 2026-11-04
- **关联**: `issue_260_jit_x86_str_subscript_else_compare_20261104.md`；
  守卫 `tests/jit/test_str_subscript_trace.al`、`test_subscript_dict_trace.al`、
  `test_if_else_trace.al`

## 根因（三处独立缺陷，全部 x86-64 后端专属，arm64 同代码绿）

1. **GUARD_CMP 对 IR_PTR/IR_BOOL 不生成比较**（`trace_compiler.cc` CompileGuardCmp）：
   只处理 `IR_INT`/`IR_FLOAT`，字符串相等 guard（recorder 对下标字符与 intern
   常量发 IR_PTR 操作数）与 bool guard 两者皆落空 → 裸 `Jcc` 读陈旧旗标——恰好
   是 borrow-slot 存储的 `or` 指令留下的 ZF=0 → guard **永不触发** → else 分支
   内层比较 99% 误判假（sumZ=41/4000 静默错值）。arm64 侧一直有
   `IR_INT || IR_BOOL || IR_PTR` 分支（`trace_compiler_arm64.cc:1077`），平台分叉
   锚点与单内预判一致。
2. **loop-tick 慢路径旗盲分支**：tick helper 返回值在 R11，但栈回调和弹栈之间
   无任何保留旗标的指令——栈调整的 `ADD` 恒置 ZF=0 → `JNE` **无条件 taken** →
   tick 检查每次都走 yield 出口（解释一轮再重入）。补 `EmitTestRegReg(R11,R11)`
   （arm64 为 `EmitCmpRegImm(X17,0)` 后 `Bcond`）。
3. **Win64 dict 下标装载读 status 槽**：helper 结果暂存 `[rsp+0]`、status 在
   `[rsp+0x20]`；回收 0x28 + 九次弹栈后暂存槽位于 `rsp-112`，而读取写死
   `rsp-80` = **status 槽**（0 + 陈旧字节当 int）→ 静默错值（w2 MSVC 独有，
   ub SysV 布局两槽同址恰好正确）。读偏移按 `_WIN32` 分流。
4. **dict 下标 helper 实参无碰撞暂存（w2 隔离探针追加）**：字符串下标路径用
   push 槽回读（PushSlotOff）布置实参，dict load/store 却直读寄存器——当
   key/value 源恰在被前序实参 mov 覆写的寄存器里（Win64 池小，`j*2` 常驻
   RCX，被 `RCX=entity` 覆写）→ **dict 实体指针被当 value 存入**（实测
   d[1..19] 全等于 dict 自身地址 0x2252E1A2550，len=20 键全在）。修复 =
   dict load/store 两侧镜像字符串路径的 push 槽暂存（`PushedRegSlotOffset`
   提升为文件静态助手，双 ABI）。此缺陷自 `3b095e87`（dict-subscript traces）
   起潜伏，此前被缺陷 3 的 load 坏值掩盖（错误总和不炸 KeyError）。

if-else 形状 w2 矩阵零 dump 面：录制是架构无关的，指向 record_prologue 时序敏感
abort（矩阵负载上下文），直跑已 PASS；修复 1-4 后按 w2 矩阵复测定性（见验证节）。

## 修复

`lang/c/jit/trace_compiler.cc`：CompileGuardCmp 增 `IR_PTR || IR_BOOL` 分支走
`EmitCmpRegReg`（arm64 镜像）；tick 慢路径 Jcc 前补 test；dict 装载 Win64 读
`rsp-112`（注释写明两平台布局差异）；dict load/store 实参改 push 槽暂存
（`PushedRegSlotOffset(reg, scratch)` 助手，字符串路径 lambda 收编复用）。

## 验证

- ub（x86-64 gcc）：修复前 `test_str_subscript_trace.al` 3/3 确定性 rc=1 →
  修复后 rc=0；`test_subscript_dict_trace.al`、`test_if_else_trace.al` rc=0；
  `-j=disable` 解释器对照 rc=0；jit 类目 `--only jit` 65/65 ×3 轮全绿（两轮补丁
  各自验证）。
- 本机 arm64：jit 类目 65/65（后端未动，无回归）。
- w2（x86-64 MSVC）：隔离探针矩阵——store-only（修复前 bad=37029 → 修复后
  ok）、load-only ok、dict/str/if-else 三守卫直跑全绿（含 Win64 布局专属的
  缺陷 3/4 面）。
- benchmark：本机 M4 当日被并行会话负载污染（负载均值 6+，pty 套件在跑），
  基准数字不可判读；改动面为 x86 后端 + tick 慢路径单指令 + dict 实参布置，
  arm64 代码生成零触碰——批次收尾静默窗口复测后按基线带内确认。
