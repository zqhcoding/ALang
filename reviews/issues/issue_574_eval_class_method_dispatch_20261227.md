# 574 — [内置函数/中] eval/exec 定义的类方法派发到无关代码（REPL 与动态类定义不可用）

- **分类**: 内置函数（eval/exec 动态求值）/ 类方法表重映射
- **风险**: 中（正确性缺陷：经 eval/exec 定义的类，实例方法调用派发进
  无关可调用对象——内建函数或另一个类的同类名方法；repl/repl.al 全程以
  eval 驱动，其 about 文本承诺的"类定义与对象创建"实际不可用；宿主嵌入
  以 eval/exec 动态装载类的场景同样命中）
- **日期**: 2026-12-27
- **状态**: tofix（2026-12-30 开发方补齐残留缺陷修复，待审计方验收）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-27 开发方修复完成，待审计方验收）

## 现象（实测，Linux 构建主机，当前树构建 output/bin/al）

REPL 会话（`repl/repl.al`，逐行 eval 驱动）里输入：

```al
class Point { a = 3 function Sum() { return this.a * 2 } }
p = Point()
p.Sum()
```

第三行报 `!! Error: method 'Sum' arguments size(0) should not exceed
parameters size(18446744073709551615)`——被调方的参数个数读到 SIZE_MAX，
派发目标已经不是 Sum 的代码。

脚本直跑（单文件，`output/bin/al <script>`）两段实测定位派发去向：

1. 主模块先直接定义 `class Point { a = 3 ... }`，再
   `eval("class Square { s = 5 function Area() { return this.s * this.s } }")`，
   调用 `q.Area()` 派发进 `Point::Sum`——栈帧显示
   `at Point::Sum`，执行 `this.a` 报
   `AttributeError: class 'Square' has no attribute 'a'`。
2. 只经 eval 定义类（无其他类）时，`q.Area()` 报
   `TypeError: abs() requires exactly 1 argument`——派发进内建 abs。

同一脚本里对照组全部正常：eval 定义的普通函数调用正常
（`Triple(4) == 12`），eval 类的实例属性初始化正常（`q.s == 5` 通过），
主模块直接定义的类方法派发正常。缺陷只在"eval 编译出的方法代码 + 方法
派发取代码索引"这一条路径。

## 期望

SPEC §15.2：eval/exec 与宿主代码共用同一运行时，动态代码内定义的类与
静态编译的类行为一致——方法调用派发进该方法自己的代码。`p.Sum() == 6`。

## 根因定位与修复（2026-12-27，本机实测）

### 根因

eval 合并（`lang/c/vm/core/eval.cc`）把 eval 编译器的代码表并入 VM
代码表时只对指令做重映射（DefineFunc/DefineGraph/DefineClass/EnterBlock
的 offset、CallDirect 系 packed 操作数），Code 结构里另有两处承载代码
索引的字段漏配：

- `methodTable`（方法名 → 方法代码索引，编译期写入）：方法派发按它取
  被调代码；
- `parentClassCodeIndex`（方法代码 → 所属类代码索引）。

两者都以 eval 编译器自身编号（基 0）记录，合并后未加 baseIdx，方法
派发取到陈旧索引，落进别的代码（abs、Point::Sum，随内存布局而定）。
且合并路径先 `InternCodeSymbols(baseIdx)` 再做指令重映射，平面镜像
`methodTableFlat`（含 property 访问器句柄）已从原始值构建，即使后补
字符串版映射镜像仍是旧的。模块导入路径（`lang/c/vm/core/import.cc`）
对 `methodTable` 与 `parentClassCodeIndex` 都做了 +baseIdx 重映射并在
导入后才 Intern，eval 路径与它不对齐——这正是本缺陷的参照面。

### 修复

eval.cc 在 push 后、`InternCodeSymbols(baseIdx)` 之前对每个 eval 代码
完整重映射：指令 offset（原有逻辑前移）+ `methodTable` 逐项 +baseIdx
+ `parentClassCodeIndex` 非零时 +baseIdx；平面镜像随后从绝对值构建。
非零守卫避免给普通函数代码的 0 哨兵注入无效索引。evalCache 命中路径
不受影响（首发时已完成重映射）。

## 复现与守卫

`tests/builtin/test_eval_class_method.al`：eval 定义类 + 实例方法派发、
同类方法互调、exec 定义类、多次 eval 代码表增长后再定义类、eval 代码内
自实例化、多实例属性独立。修复前直跑退出 1（`q.Area()` 报 abs 参数
错误）；修复后全过。

聚焦回归与 REPL 手工会话核验随验证轮补记。
