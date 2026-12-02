# Issue #425: [jit·高] x86_64 构造 pin 释放调用游离于全量寄存器保存纪律之外，摧毁活跃 IR 值

- **分类**: JIT（x86_64 后端寄存器纪律）
- **风险**: 高（Linux x86_64 宿主：跟踪构造对象的内联方法读取结果被 helper 内部残留寄存器值替换——静默错误结果，无崩溃；arm64 后端不受影响）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，pin 释放纳入全量寄存器保存纪律（9 push/pop + 保护区实参设置）；守卫 tests/jit/test_jit_inline_arith_ctor.al，x86 实机 ctor 守卫与 jit 类别回归）

## 事实链

- 构造 pin 释放（EmitReleaseObjectRef → LangJitReleaseObjectRef → GcUnref）由编译主循环的
  last-use 钩子在该节点编译代码**之后**发出，此时该节点的结果/操作数寄存器全部活跃。
- 其余所有 x86_64 helper 调用点（call/attr/newobject/store）都先做 9 寄存器全量 push、
  调用后全量 pop；**释放是唯一游离于该纪律之外的调用点**——原实现只保存 RAX，
  helper 的 C++ 内部用法（GcUnref 的 scratch 寄存器）会摧毁任意活跃的调用方保存寄存器。
- 两种实测形态（tests/jit/test_jit_inline_arith_ctor.al 的 workCtor trace，释放挂在
  节点 12（attr load flatIdx=1，结果 y 在 RDI）之后）：
  1. y（RDI）被改写成 helper 内部残留的堆指针 → x+指针 累进 acc，jit 结果 = 堆指针 +
     尾部整数（实测尾 32 位恒为 0x2C602FDF 一类的稳定对象偏移，ASLR 仅影响高位）；
  2. 保存 RDI 后仍错：RDX（acc，恰好活跃）被 GcUnref 残留值（实测 0）替换 →
     acc 每轮退化为 0+x+y，jit 结果 = 最后一轮单项（n=2000 时 3999，n=1100 时 2199，
     均为 2·(n-1)+1）。
- gdb 单步证据：acc 槽在 load 时持有正确累计值（kTagInt|1044484）；两次 attr 调用的
  push/pop 对完整恢复 RDX；释放调用后的 add 读到 RDX=0——丢失点即释放调用本身。
- 触发条件最小化：内联方法体用 self.x/self.y 读跟踪构造的新对象（裸 x + y 走
  LoadLocal 重载路径，不经此寄存器链）+ 热循环构造。GC 关闭、tick 关闭均复现。
- n≤1022 时热阈值（1021）之前解释器全程执行，不触发；n≥1100 起复现，属确定性错误。

## 修复方向

EmitReleaseObjectRef 采用与其他调用点相同的 9 寄存器全量 push/pop 纪律
（SysV 加 sub 8 保持 16 对齐，Win64 用 0x28 shadow space），实参在保护区内重新设置。
守卫沿用 tests/jit/test_jit_inline_arith_ctor.al：修复前 Linux x86_64 数值断言失败，
修复后通过（jit=interpreter=4,000,000）。

## 附带观察（同族纪律备忘，不构成本票修复范围）

1. x86_64 各 helper 调用点只全量保存 GP 寄存器，XMM 仅 float 属性路径保存 XMM0-5；
   SysV 下 XMM0-15 全部 caller-saved，深调用的 helper（JitNewObject → RunClassInit
   字节码执行）理论上可摧毁 XMM6-15 中的活跃 float 值——现网未观测到（float trace
   活跃值未超出保护集），留作 #369 家族审计的独立观察项。
2. CompileNewObject 死结果释放路径当前恰逢 RDI 空闲（class ref 刚死）未爆雷，
   修复一并覆盖。
