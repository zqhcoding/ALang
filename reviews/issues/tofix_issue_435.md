# 435 — [compiler/medium] Module loop binding reads the intrinsic instead of the element

分类：编译器名称解析。风险：中。日期：2026-12-07。状态：tofix（修复完成，待审计方验收）。

## 现象与契约

模块级 `for id : ["open", "save"]` 的循环体读取 id，结果是 id 内置函数对象，而非当前字符串。
循环应将当前元素绑定到元素变量。语言规范“内置符号遮蔽与类方法重名”也明确模块级变量绑定可以覆盖内置函数。
实际列表中两个元素均为内置函数，第一次断言失败。预期两个字符串依次保存，退出码 0。

## 复现

独立用例：`tests/control_flow/test_for_intrinsic_name_binding.al`，无导入和应用依赖。

```al
values = []
for id : ["open", "save"] {
    values.append(id)
}
assert(values[0] == "open", "loop binding must shadow the intrinsic")
assert(values[1] == "save", "each iteration must update the binding")
```

macOS arm64，使用部署解释器；AL_BIN 指向 output/bin/al：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/control_flow/test_for_intrinsic_name_binding.al
```

实际退出码 1，诊断正文：`AssertionError: loop binding must shadow the intrinsic`。
无标准库依赖；首次新建入口同样复现。观察列表元素为 intrinsic 而非 str。

## 根因方向及验收

检查模块级循环目标绑定是否登记内置名称遮蔽，以及循环体读取是否仍走内置符号快路。
普通非内置元素变量取得正确字符串，问题与循环目标名字冲突相关。
不能要求调用方换名规避合法绑定。验收涵盖循环内读取、元素收集、循环后可见值、
与普通模块级赋值的遮蔽一致性、首次编译和缓存加载行为。

## 根因（开发方定案）

`InitIntrinsicSymbols` 把全部内置名（含 `id`）预登记在模块符号池最前部（槽位序号
小于 intrinsicSize_）。模块级 `for id : [...]` 的元素名在池中已存在，`CompileFor`
走"复用既有槽位"分支；该分支只登记 localDeclNames 与模块函数重绑定标记，不向
`moduleScopeShadowedIntrinsics_` 登记遮蔽。循环头每轮把元素 StoreLocal 进模块帧
槽位（模块帧分支还会同步模块 attrs），存储面完好；但循环体读取经 `CompileName`
的内置快路命中 `Inst_LoadIntrin`——按槽位序号直接压内置描述符，完全不读帧槽位，
所以观察列表里全是内置函数对象。模块级赋值（`CompileAssign` 预登记）、`import`
绑定、函数/类定义三个绑定站点都已登记该遮蔽集，`CompileFor` 是唯一遗漏的模块级
绑定站点。函数作用域不受影响：函数符号池无内置预登记，元素走新建局部分支，读取
不经过内置快路。

## 修复（开发方）

两处登记，均只在模块作用域（`CurrentCode().type == CodeModule`）且元素槽位序号
落在内置区（`elemIndex < intrinsicSize_`）时生效（`lang/c/compiler/stmt_control.cc`）：

1. 通用路径（`CompileFor`）：在迭代器表达式物化为隐藏临时之后、循环头之前登记。
   登记点放在迭代器编译之后是关键：迭代器是循环前快照，`for sorted : sorted(xs)`
   的迭代器求值必须仍解析到内置 `sorted`；若先登记，迭代器会读到未写入的槽位
   （SlotInvalid → FindLoadedName 落空 → NameError）。
2. `range(N)` 特化路径（`CompileForRangeSingle`）：在界表达式物化为隐藏临时之后、
   循环体之前登记，同理保住 `for len : range(len(xs))` 中界表达式对内置 `len`
   的循环前读取。

登记为永久生效，与模块级赋值/`import` 遮蔽一致：循环后元素名保持最后一次迭代的
值，与"普通循环变量保留最后值"的既有守卫及本单验收标准一致。`import` 命名空间
复用内置槽位的场景（如 `import import_shadow/bool`）遮蔽本就由 import 登记，此处
插入为幂等，命名空间恢复逻辑不受影响。

## 验证（开发方）

- 守卫 `tests/control_flow/test_for_intrinsic_name_binding.al` 修复前 RED（首次
  断言失败，退出码 1），修复后 14 组场景全绿：循环内读取、元素收集、循环后可见值、
  与模块级赋值遮蔽一致性（循环后再赋值重绑同槽位）、循环前描述符读取、range 特化
  路径 + break、逆序迭代、自引用迭代器快照、嵌套同名循环、连续循环 + break、循环内
  闭包、循环体内元素写回（下一轮重存、循环后保留末轮写值）、迭代器单次求值、函数
  作用域对照（函数内循环局部遮蔽，模块级内置函数仍可调用）。
- 新增交互守卫 `tests/module/test_import_intrinsic_forloop_restore.al`：import
  绑定占用内置槽位（`import import_shadow/bool`）+ 模块级 `for bool` 循环复用该
  槽位 + 循环后命名空间恢复 + import 自身表面派发，全绿。
- SPEC 同步：§7.5.8 覆盖面补模块级 for-in 元素绑定、for-in 注记补遮蔽细则
  （zh/en 双语），`tests/SPEC/5_control_flow/2_loop/2_for_in/test_for_in.al` 与
  `tests/SPEC/7_class/5_method/8_intrinsic_shadow/test_method_intrinsic_shadow.al`
  各补对应守卫，均绿。
- 聚焦回归 control_flow/module/builtin/functions 双轮（缓存创建 + 缓存加载）：
  200/203 ×2，两轮失败集一致（无跨轮不一致）。唯一失败为三张预存在红
  （`test_module_return_local.al`、`test_if_return_try_body_execution.al`、
  `test_module_path_multi.al`），stash 修复后重建复跑同样失败，与本修复无关，
  已另立案（`reviews/issues/issue_437_module_return_stale_guards_20261207.md`、
  `reviews/issues/issue_438_module_path_syspath_entry_dir_20261207.md`）。
- 缓存加载行为：双轮的第二轮从 .alc 加载，遮蔽集只影响编译期指令选择，缓存
  回放同一指令序列，两轮行为一致。
