# tofix_issue_506 — 模块级函数按名自引用恢复模块绑定读取，补齐函数帧的闭包身份

- **状态**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_506_imported_module_self_reference_closure_identity_20261217.md`

## 根因

- 回归由 `1e7b3307c` 引入（嵌套函数自引用改为运行闭包的那一批），不在缺陷单初步分析怀疑的
  code intern、入口扁平表重建或精确根闭包提交里。
- 该提交让"函数体内按值读取自己的名字"一律编译为 `LoadSelf`（从当前帧 `retainedCallable`
  取运行闭包）。这条规则按 SPEC §6.5 只应作用于嵌套函数，实现却对模块级函数同样生效。模块级
  函数的自身名字读取在回归前编译为 `LoadGlobal`（模块绑定读取，与在其他函数中读取同名名字
  一致），不依赖帧身份。
- 触发条件是调用路径，不是"入口脚本 vs 被导入模块"：模块级语句里的 `x = _F()` 编译为
  `LoadLocal + DoCall`（带身份），夹具里是 `_InitSeed` 在函数体内调用 `_Entropy`，编译为
  `CallDirect`，其快路径 `PushFrame` 不带闭包身份。入口脚本里同一形状（从另一个函数调用）
  实测同样报错；缺陷单的入口对照之所以通过，是因为对照的调用写在模块级。
- 同一条错还有三个帧入口缺身份，用探针对嵌套函数和模块级函数逐一实测确认：关键字实参调用
  （`InstDoCallKw` 经 `CallCode`，anchor 被非生成器分支忽略）、原生回调（`CallFunctionAndReturn`
  不落 anchor，sorted/map/filter/reduce 与模块 API `Call` 都走这里）、`obj.fn()`（`InstCallMethod`
  两处属性持有闭包分支）。

## 修复

- 编译器：`Code` 新增编译期字段 `isNestedFunction`（不序列化，`CompileFunction` 创建函数代码时
  赋值）；`CompileName` 的 `LoadSelf` 条件追加该字段。模块级函数的自身名字读取恢复为 `LoadGlobal`。
  编译器源码指纹随源码变化，回归窗口内生成的 `.alc` 全部自动失效。
- VM：嵌套函数继续用 `LoadSelf`，其余帧入口补齐闭包身份。`CallCode` 把调用方传入的
  `closureAnchor` 写入被调帧 `retainedCallable`（关键字实参调用、按名派发的可调用、直接自调用
  受益；`InstDoCall` 传空并在 push 后自行移入栈槽）。`CallFunctionAndReturn` 把 anchor 移入帧
  （sorted/map/filter/reduce 回调、模块 API `Call`、调试钩子受益）。`InstCallMethod` 两处属性
  持有闭包分支写入 `retainedCallable`。`InstCallDirect` 回退分支只把调用方的身份交给自调用与
  生成器目标——`CallCode` 现在会把拿到的身份落帧，非自调用不得承接调用方的闭包；生成器分支
  必须拿到 anchor，否则会从实参下方弹出一个不存在的函数槽（直接调用的栈布局没有函数槽）。
- JIT 无需处理：录制器对未支持指令按既有约定中止并回落解释器；JIT 的方法调用经
  `CallFunctionAndReturn`，随本次修复带身份（方法体不发 `LoadSelf`，无行为变化）。
- 已知不处理的路径：`RunMethodFinalizer` 有意传空 anchor（闭包形式的 `__finalize` 若按值读
  自己的名字仍会报这条错）；`RunFunctionToCompletion` 目前没有调用方。

## 守卫

- `tests/functions/test_function_self_name_call_paths.al`（新增）：模块级函数经直接调用、关键字
  实参、sorted 回调、map 回调按值读自己的名字并断言等于模块绑定；嵌套函数经关键字实参、回调、
  属性持有调用、标注默认参回退、协程派生、生成器帧按值读自己的名字。
- `tests/SPEC/6_functions/5_nested/test_module_scope_self_name.al`（新增）：对应 SPEC §6.5 新段落
  的薄测试。
- 缺陷单复现 `tests/SPEC/13_module/1_import/14_self_reference_on_import_path/` 不改，修复后转绿。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §6.5 在"递归自调用不受此规则影响"段后新增一段：模块级函数按值
读取自己的名字解析为该名字的模块绑定，任何调用路径一致，不形成捕获。

## 验证记录（macOS arm64，release 构建，2026-12-17）

- 修复前（HEAD `9a80bc3bf`）：缺陷单复现退出码 1；函数内直接调用、关键字实参、sorted 回调、
  `obj.fn()`、模块级函数关键字实参五种形状全部报 "self reference in a frame without a running
  closure (closure identity missing on the call path)"。
- 修复后：复现退出码 0；`-c` 确认模块级函数的自身名字读取编译为 `LoadGlobal`、嵌套函数仍为
  `LoadSelf`；聚焦套件 `--only functions,module,builtin,native_module,class,jit --double`
  363/363 × 2 轮通过；SPEC 套件 453/453 通过。
- 复现命令（字节码缓存关闭，排除陈旧缓存）：
  `al --bytecode-cache=disable -s tests/SPEC/13_module/1_import/14_self_reference_on_import_path/test_module_self_reference.al`
