# issue_617: 匿名函数自引用环经三目或短路运算包裹后绕过持有者名登记，每次创建约 125 字节滞留

- **类别**: 编译器 / 闭包环检测（匿名函数字面量被条件表达式或短路运算包裹时的持有者名登记）
- **风险**: 中（默认的引用计数模式下常驻内存随创建次数线性增长，`gc.collect("cycle")` 与 `gc.collect("full")` 都不回收；
  没有编译错误，没有运行时错误）
- **日期**: 2027-01-02
- **状态**: open（守卫已写入仓库，修复前判负）

## 现象

匿名函数在函数体内读取持有它的变量名时形成自引用环。右值直接是匿名函数字面量的形态已经处理：单目标赋值（`a = function() { return a }`）
与多赋值目标（`a, b = [function() { return a }, 1]`）都不滞留。同一个字面量如果被三目运算或短路运算包裹，滞留复现：

- `a = true ? function() { return a } : 0`
- `a, b = [true ? function() { return a } : 0, 1]`
- `a = true && function() { return a }`
- `a, b = [true && function() { return a }, 1]`

括号包裹（`a = (function() { return a })`）不受影响，解析器会脱掉括号。

## 复现测试用例

`tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al`（仅用内置 `assert` 与输出，无外部依赖）。

```
cd <checkout>
output/bin/al tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al
```

修复前的输出（退出码 1）：

```
[AL3001] tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al:62:5: AssertionError: anonymous self-reference ring retains process memory (single target, conditional operand)
    assert(FootprintSettles(shape[1]),
```

守卫在第一个判负形态处中止，其余三个形态的实测见下一节。

## 实测结果

macOS arm64 release 构建，2027-01-02。每轮创建 40000 次后调用 `gc.collect("full")`，表中是各轮结束时的常驻内存（KB）。

| 形态 | 第 1 轮 | 第 4 轮 | 第 7 轮 | 判定 |
|---|---|---|---|---|
| `a, b = [(function() { return a }), 1]`（括号，对照） | 32352 | 32752 | 32752 | 平台稳定 |
| `a, b = [true ? function() { return a } : 0, 1]` | 37984 | 53120 | 73256 | 每轮约 +5000 KB |
| `a = true ? function() { return a } : 0` | 35488 | 50736 | 65792 | 每轮约 +5000 KB |
| `a, b = [true && function() { return a }, 1]` | 71776 | 87008 | 102128 | 每轮约 +5100 KB |
| `a = true && function() { return a }` | 107136 | 122208 | 137296 | 每轮约 +5100 KB |

每轮 40000 次创建增长约 5 MB，折合每次创建约 125 字节，与包裹前的两种形态修复前的滞留量级相同。四个形态里 `a()` 都返回函数自身。

## SPEC 依据

SPEC §6.7 规定每个帧的局部变量独立于其他帧，闭包按值捕获所在帧的变量。SPEC §17 规定引用计数是默认回收方式，用户自建的引用环在
纯引用计数模式下不能回收。匿名函数读取自身持有者的名字不是用户自建的环：它是编译器为这类字面量选择的作用域解析结果，
直接字面量形态已经改为读取运行闭包自身，不形成环。同一个字面量被条件表达式包裹时语义不变，不应因为包裹而变成环。

## 根因方向

`lang/c/compiler/stmt_assign.cc` 与 `lang/c/compiler/expr_containers.cc`：单目标赋值与多赋值目标只在右值元素本身就是匿名函数
字面量（`ExprType_AnonFunc`）时给出持有者名（`pendingAnonHolderName_`）。三目分支与 `&&`/`||` 的右操作数是另一个表达式节点，
其内部的匿名函数字面量拿不到持有者名，按普通作用域链读取外层变量，闭包经上值持有自己。

## 影响

下游用 `flag ? function() { ... } : other` 或 `cond && function() { ... }` 的写法按条件选择回调时，回调里读取自己的持有者名
（例如定时器闭包重新登记自己）就会每次创建滞留。长时间运行的进程内存持续增长。

## 修复方向

右值不是直接的匿名函数字面量时，在条件分支与短路运算的右操作数中查找匿名函数字面量并传递持有者名；或者在环检测阶段把
这类形态识别为环并按既有的环拒绝规则处理。

## 验收标准

1. `tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al` 通过，退出码 0。
2. `tests/error/test_anon_capture_ring_leak_free.al`、`tests/error/test_anon_capture_ring_multi_target_leak_free.al`、
   `tests/error/test_class_method_nested_capture_cycle_reject.al` 继续通过。
3. `tests/error` 类目通过。

## 关联

#524 与 #587 修复了直接字面量的单目标与多赋值目标形态；本单是同一缺陷家族在包裹形态下的残留。
