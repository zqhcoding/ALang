# 193: [编译器/高] 类字段初始化器调用本地模块函数：编译期内部断言 InstStoreLocal check fail，诊断没有位置信息

## Category
编译器：类字段初始化器表达式编译、模块符号解析、局部槽位分配的交叉

## Risk
高。编译必然失败，且没有文件/行号上下文：SPEC §7.2（属性初始化器）与 §12.1.10（模块名解析）
覆盖的合法写法被内部断言拒绝，既不产出诊断也不产出字节码。下游代码库常用的字段初始化
惯用法（如 `root = LibRoot() + "/.config"`）整类被阻断。这是编译期问题，与 JIT/ASan/平台无关。

## Date
2026-10-19。复现材料 2026-10-17 已写入文件但未归档工单，本次补建；实测当日基线 HEAD 仍复现。

## Status
resolved（2026-11-07 审计方验收通过：守卫 test_class_attr_init_module_fn_call.al 转绿（class 聚焦 79/79 ×3）；RunClassInit drain + AnchorIP 修复形态复核无回归）


## Root cause (confirmed)
字节码本身编译正确（初始化器指令序列为
`DefineFunc / StoreLocal / LoadGlobal LibRoot / DoCall / fused-add / StoreLocal`）。
断言失败发生在 VM 执行期：`VM::RunClassInit()`（class_ops.cc）是一个独立的嵌套解释循环，
用它自己的 `frame_->pc` 逐条执行类初始化指令。对 `os.getEnv` 这类原生函数，
`InstDoCall` 内联同步执行、不压帧，所以对照组全部正常。而对 ALang 函数，
`DoCall → CallCode` 只压入被调帧就返回，函数体由外层主派发循环驱动，嵌套循环不是
主循环。于是 `RunClassInit` 的下一轮迭代把被调函数帧的 pc（=0）当作类初始化指令
列表的游标，从 pc 0 重放 `DefineFunc/StoreLocal`，`InstStoreLocal(offset=1)` 落在被调
函数（无参数、无局部变量）的符号表上，触发 `load_store.cc` 的 `offset < LocalSyms().size()`
内部检查。即：字段初始化器里任何 ALang 函数调用（不止模块函数）都会走到这条损坏路径，
此前没有人写过该形态，所以一直没有暴露。

## Resolution
`RunClassInit` 在每条指令执行后 drain 多出来的帧：只要 `frameDepth_` 超过进入时的
初始化帧深度，就地以与 eval.cc 嵌套循环相同的方式执行被调帧直到返回。`InstReturnVal`
把结果落在初始化帧的操作数栈上，表达式继续，与方法体内调用完全同权。协程让出
（async I/O）在初始化器调用内无法完成对象构造，改为抛出带位置的明确诊断，而不是自旋。
JIT 路径（jit_runtime.cc 对 RunClassInit 的直调）同样受益。

## Observed behavior (measured)
类字段初始化器中调用本地模块导入的函数时，编译直接以内部检查失败退出：

```
ERROR [load_store.cc:290 InstStoreLocal] 'offset >= 0 &&
static_cast<size_t>(offset) < LocalSyms().size()' is not true. check fail.
Exit code 1, no file/line context, nothing executes.
```

两种 import 形态均触发（同一最小复现）：

- 模块别名：`import class_attr_init_module_fn_lib as F` + `F.LibRoot()`
- 符号别名：`import class_attr_init_module_fn_lib.LibRoot as LibRoot`（复现用例采用此形态）

对照组（同一编译器、同一会话全部通过）：

- 同一初始化器调用 `os.getEnv`（stdlib 模块）：编译运行正常；
- 同一本地模块函数调用写在方法体内：处处正常；
- 仅字面量初始化器加方法内模块调用：正常。

即：只有本地模块函数与字段初始化器这一交叉组合会触发。

## Impact
- 合法程序无法编译。报错是内部断言而非定位诊断，违反诊断质量基线：用户错误必须给出
  位置与指引，编译器内部不一致必须以编译器 bug 呈现。
- 字段初始化器是每实例表达式（SPEC §7.2），对模块工具函数的引用与方法体内应完全同权
  （SPEC §12.1.10）。

## Root-cause direction
初始化器表达式的发射上下文与外层作用域的局部符号表不一致：`InstStoreLocal` 收到的
offset 在初始化器编译帧的 `LocalSyms()` 里没有对应注册项（即指向不存在的局部槽）。
方向有二：

1. 初始化器走独立编译路径时，模块限定名解析按外层作用域的局部编号发射 Store，而
   初始化器帧的 LocalSyms 未同步注册（尺寸/编号错位）；
2. 初始化器表达式内对导入符号的名字解析错误地落入了局部槽位分配路径（应走模块或全局
   符号）。这与 #132 家族（幻影局部）相关但触发条件不同：#132 是函数体内属性读遮蔽，
   此处是初始化器帧内根本没有该局部表项。

## 复现命令

```bash
output/bin/al tests/class/cross_module_import/test_class_attr_init_module_fn_call.al
# 期望（SPEC §7.2 / §12.1.10）：exit 0，两条 assert 通过
# 实测：exit 1，内部断言（见 Observed behavior）
```

## 复现用例

- `tests/class/cross_module_import/test_class_attr_init_module_fn_call.al`（主用例，
  头注完整记录触发/对照形态与期望语义）
- `tests/class/cross_module_import/class_attr_init_module_fn_lib.al`（配套本地模块）

按开发方惯例故意保持红色（FAIL）：不加 `.expected` 记录当前错误输出，守卫维持 FAIL 直到
修复合入主干后转绿（断言校验正向语义），避免把内部断言固化成契约。
