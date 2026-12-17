# tofix_issue_502 — JIT 构造路径补上 weak 属性包装

- **对应缺陷单**: `reviews/issues/issue_502_jit_ctor_skips_weak_wrap_20261217.md`
- **状态**: 2026-12-17 开发方修复，待审计方验收

## 根因

`JitNewObject` 把构造帧变量直接移入 flatAttrs，没有做解释路径 `InstNewObject` 的 `weak` 属性包装；
经编译跟踪构造的对象，其 `weak` 属性强持有实参。

## 可达性实测（macOS arm64 Release，AL_JITSTATS）

- 模块顶层循环不进 JIT（设计如此，whitelist 拒绝），守卫必须把构造循环放进函数帧。
- 跟踪内发生容器写（`append`、下标存储）、对象属性存储、`weak` 属性读取时，记录中止并封禁该循环
  （`aborts=1(ban=1)`），回退解释路径。实测记录：仅 NewObject 加局部存储与整数运算的循环可编译
  （`compileOk=1`）。
- 因此编译构造的对象经**函数返回值**逃逸到调用方。实测形态：循环内 `p = Payload(); h = Holder(p)`，
  循环外返回 `h`，调用 30 次收集返回值。修复前 30/30 个返回的 holder 全部强持有各自的 payload
  （`weak` 属性读到对象）；修复后 0/30。
- `Holder(p)`（带对象实参的构造）在跟踪内编译并执行，`JitNewObject` 路径确认可达（probe 编译
  `compileOk=1`、`traceEntries>0`）。

## 修复内容

- `JitNewObject` 镜像解释路径：落在 `weak` 属性槽位上的构造实参（非 void）经 `WeakAttrWrap` 包装。
- `VM::WeakAttrWrap` 从 private 提升为 public（jit_runtime.cc 不是 VM 成员），注释同步。

## 验证记录

- 守卫 `tests/gc/test_gc_weak_attr_jit.al`：修复前 RED（30/30 存活）、修复后 GREEN，rc 与 cycle 两种
  模式各三次直接运行通过。
- gc、jit 两类聚焦回归（六轮形态）：168×3 + 83×3 全绿。

## 待审计方

- ASan 构建复跑守卫与 gc 聚焦套件（包装路径涉及 holder 对象的分配与注册表挂接）。
