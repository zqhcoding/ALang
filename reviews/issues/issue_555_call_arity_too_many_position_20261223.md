# 555 — [VM 错误报告/中] 普通函数调用"实参数超过形参数"的 TypeError 不携带调用位置，报头缺 file:line:col 与指示符

- **分类**: VM（Virtual Machine，虚拟机）运行时——函数调用序列的参数个数校验与调用点位置（call-site position）报告
- **风险**: 中（不崩溃、不影响执行语义，只影响诊断质量：报错完全没有行号列号，排障时只能靠栈帧回猜调用点；同族的"缺少必需参数"错误带有正确位置，行为不一致）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 修复已落库，等待审计方验收）

## 现象（实测）

1. **复现用例**：`tests/error/test_call_arity_too_many_position.al`，只使用语言自身能力，不依赖任何模块导入。
   用例在第 9 行对零参数函数传入一个实参：

   ```alang
   #!al
   function Greet() {
     return "hello"
   }

   Greet("ALang")
   ```

   - 运行命令：`output/bin/al tests/error/test_call_arity_too_many_position.al`
   - 退出码 1，原始输出（macOS arm64，master 源码构建的 `output/bin/al`）：

     ```
     [AL3001] tests/error/test_call_arity_too_many_position.al: TypeError: function arguments size(1) should not exceed parameters size(0).
     Stack trace (most recent call first):
       at Greet (tests/error/test_call_arity_too_many_position.al:0)
       at <main> (tests/error/test_call_arity_too_many_position.al:9)
     ```

   报头只有文件名，没有 `行:列`，也没有源码回显与 `^` 指示符；被调帧行号为 `0`。
2. **对照实验**（同族错误，均为文件模式直接调用）：

   | 用例 | 错误形态 | 报头位置 | 指示符 |
   |---|---|---|---|
   | `tests/error/test_call_arity_direct_position.al`（普通函数，实参少于形参） | `missing required argument` | `:8:1:` 正确 | 有（指向调用表达式） |
   | `tests/error/test_call_arity_method_position.al`（方法调用，实参少于形参） | `missing required argument` | `:10:1:` 正确 | 有 |
   | 临时探针：普通函数值 `fn = Greet; fn("ALang")` 多传参 | `function arguments size(1) should not exceed parameters size(0).` | **无位置** | **无** |
   | 临时探针：方法调用 `Greeter().Greet("ALang")` 多传参 | `method 'Greet' arguments size(1) should not exceed parameters size(0).` | `:8:1:` 正确 | 有 |

   即：缺陷范围是普通函数与函数值两条路径的"实参数超过形参数"校验；方法调用的多传参校验与全部"缺少必需参数"校验都携带正确位置。
3. **下游实测到的同源形态**。在下游仓库的真实程序里，同一校验在嵌套调用（回调分发）中触发时，报头位置解析为与调用点无关的其它行（如报头指向某分发辅助函数的第 86 行，而真正的调用发生在对话框确认回调内）。同一根因：报头位置取自"抛出时刻当前帧"的位置，而不是调用点保存的位置。

## 期望

"实参数超过形参数"的 TypeError 与"缺少必需参数"的 TypeError 一致：报头携带调用点的 `file:line:col`，
并回显调用行、用 `^` 指示符指向调用表达式。复现用例的期望输出形态（`.expected` 已按此落库，修复前判红）：

```
:9:1: TypeError: function arguments size(1) should not exceed parameters size(0).
    ^~~~~~~~~~~~~~
```

栈帧形态不要求改动："缺少必需参数"家族中被调帧同样显示 `:0`（调用未进入函数体，被调帧无已执行行），属共有行为。

## 实际

报头不携带任何行号列号，无源码回显与指示符；唯一的位置信息是栈帧里 `<main>` 帧的调用行号。
定位调用点只能人工回猜，嵌套调用场景下尤其困难。

## 环境

- macOS（darwin，arm64）。
- 本仓库 master 分支源码构建的 `output/bin/al`，默认配置（未设置影响调度或 GC 的环境变量）。
- 文件模式直接运行 `.al` 脚本；代码串模式（`--code`）下同样复现。

## 根因分析

### 相关的代码事实

均在 `lang/c/vm/core/ops/class_ops.cc` 的 `VM::CallCode`（函数调用核心路径）：

1. **调用点位置在切换帧之前捕获**。第 330-332 行在 `PushFrame` 之前把调用者的调用点位置保存到局部变量
   `callerLineno`、`callerColStart`、`callerColLen`；第 333 行执行 `PushFrame(codeIndex)` 切入被调帧。
   位置辅助函数（`GetCurrentLineno` 等）读取的是"当前帧"的位置，切换之后它们返回被调帧的位置。
2. **"缺少必需参数"分支正确使用了保存值**。第 396-397 行的 `missing required argument` 抛出与第 403 行的
   `ValidateParamTypes` 调用都传入 `callerLineno, callerColStart, callerColLen`，因此报头位置正确。
3. **"实参数超过形参数"分支没有使用保存值**。第 351-356 行的 `arguments size(N) should not exceed parameters size(M)`
   抛出（第 355 行）传入的是 `GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()`——
   此时帧已切换（第 333 行），这些辅助函数返回被调帧的位置。被调帧尚在函数序言、没有任何已执行语句，行号为 `0`。

### 错误渲染行为

错误位置报告器在行号无效（`0`）时不渲染 `file:line:col` 前缀与指示符，于是报头退化为只有文件名的形态
（对照实验表格中前两行与最后一行证明了渲染器本身工作正常：只要传入有效位置，`file:line:col` 与 `^` 指示符都会出现）。

### 修复方向（供开发参考）

第 355 行的抛出改用已捕获的 `callerLineno, callerColStart, callerColLen`（与第 396-397 行、第 403 行同型）。
由于 `callerLineno` 等在第 330 行就已捕获，改动只影响这一条抛出语句，不涉及调用序列的其它行为。

修复后的回归标准：`tests/error/test_call_arity_too_many_position.al` 在测试套件的三种运行模式下全部通过
（退出码 1，且输出包含 `:9:1: TypeError: function arguments size(1) should not exceed parameters size(0).` 与指向
调用表达式的指示符行）。

## 修复记录（2026-12-23，开发方）

`VM::CallCode`（`lang/c/vm/core/ops/class_ops.cc`）在切换帧之前除 `callerLineno`、`callerColStart`、
`callerColLen` 外同时按值捕获调用者文件名 `callerFileName`（原实现在帧切换后取 `GetCurrentFileName()`，
读到的是被调帧的源文件，跨模块调用时报头文件与行号列号会分属两个文件）。"实参数超过形参数"分支的抛出
改用这四个捕获值；同函数内"缺少必需参数"分支原来也是被调帧文件配调用者行列，同样改为捕获值，两支的报头
位置统一为完整调用点。报错文案与栈帧形态不变。共享辅助函数 `ValidateParamTypes` 的参数类型分支由
spawn/generator/尾调用等多条路径复用、无调用者文件上下文，本次不改。

验收：`tests/error/test_call_arity_too_many_position.al` 的 `.expected` 两个模式（`:9:1: TypeError: ...`
与指示符行）均命中，退出码 1；error 类目聚焦套件三种运行模式 96/96 全绿。

状态改为 tofix：修复已落库，等待审计方验收。
