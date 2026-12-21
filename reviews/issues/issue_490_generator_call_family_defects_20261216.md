# Issue #490: [VM/高] 生成器调用族三处缺陷：临时闭包的 upvalue 数组释放后使用、关键字调用栈下溢、自调用内联执行

- **分类**: VM（生成器调用路径；协程帧与闭包的生命周期）。
- **风险**: 高。三处都可由普通用户代码触发：一处是释放后使用（内存破坏），一处是栈下溢（进程中止），
  一处是语义错误（递归生成器返回错误结果）。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_490_resolved.md`）。原状态记录：tofix（2026-12-16 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_490.md`）

## 现象（实测）

三处缺陷同属生成器调用路径，一次持有者盘点全部确认。macOS arm64、ASan 构建（`build.sh -A`）。

### 1. 临时闭包生成器的 upvalue 数组释放后使用

生成器帧借用了闭包的 upvalue 数组指针，但没有任何位置在调用后持有闭包：普通调用在 `CallCode`
返回后把函数槽移入被调帧的 `retainedCallable`，生成器分支直接把函数槽弹出丢弃；生成器帧
（`MakeGeneratorFromCall`）既不设置 `retainedCallable`，也不设置 `HeapFrame::retainedClosure`
（只有 `co` 派生路径设置后者）。调用方不再持有闭包时（外层函数返回、帧槽被复用），`~CallableExt`
释放每个 upvalue 并 `delete[]` 数组，挂起的生成器恢复时在 `InstLoadUpvalue` 读到已释放的内存。

探针：`MakeGen` 返回 `function() { yield x }` 的调用结果（x 为捕获的局部变量），创建后做 50 次
无关调用复用帧槽，再 `g.next()`。ASan 报告 heap-use-after-free，读点 `InstLoadUpvalue`，释放点
`CallableExt::~CallableExt`（`delete[] upvalues`），分配点 `BindClosureUpvalues`。不加帧复用时
探针静默通过（陈旧帧仍持有闭包），说明该缺陷平时以静默内存破坏的形态存在。

### 2. 关键字参数调用的生成器使操作数栈下溢

`CallCode` 的生成器分支无条件执行 `stack.Resize(stack.Size() - argsSize - 1)`（弹出实参加函数槽），
而关键字调用路径（`InstDoCallKw`）在进入 `CallCode` 前已经弹出函数槽，分支多弹一个槽，栈尺寸
下溢为巨大值。探针 `g = G(a = 5)`（G 为含 yield 的函数）在 ASan 下报 allocation-size-too-big
（`SlotStack::Grow` 请求 0xfffffffffffffff8），进程中止。按名分发的方法调用路径（无函数槽）同样
受影响。

### 3. 生成器自调用在复用帧上内联执行函数体

`InstCallDirect` 的快速路径与 `InstCallDirectLocalConstSub` 的复用路径、以及把
`CallDirect(self) + ReturnVal` 融合为 `TailCallSelf` 的编译期 pass，都没有排除生成器代码。生成器
自调用（如递归生成器 `return G(n - 1)`）在复用的当前帧上继续执行函数体，而不是构建新的生成器
对象并把它作为返回值。探针：`G(1)` 第一次 `next()` 得 1，第二次 `next()` 得 0（内联运行了
`G(0)` 的函数体）；正确行为是第二次 `next()` 抛 `StopIteration`，返回值携带新的生成器对象。

## 根因方向

生成器调用的三个入口（位置参数调用、关键字调用、自调用快速路径）都没有遵循同一条契约：生成器帧
借用闭包的 upvalue 数组，因此调用方必须把闭包槽交给生成器帧持有到生成器结束；生成器调用必须
构建生成器对象，永远不能内联执行函数体。普通调用路径靠 `retainedCallable` 满足前半条契约，
生成器路径三处全部缺失。

## 影响

- 挂起的生成器恢复时读取已释放内存，静默破坏或崩溃；ASan 构建下必现。
- 关键字参数调用的生成器使进程中止。
- 递归生成器返回错误结果。
- 守卫用例随修复提交，本单的探针形态内联在上文。
