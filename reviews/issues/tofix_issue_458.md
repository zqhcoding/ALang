# tofix_issue_458 — 模块热重载落地

- **状态**: open（2026-12-10 开发方实现；2026-12-12 按审计意见修订；2026-12-14 需求方验收退回：进程内的文件变更通知没有交付，见需求单"验收意见"一节）
- **对应需求单**: `reviews/issues/issue_458_module_hot_reload_20261210.md`

## 设计（需求单中的方案三：语言级 reload 入口；--watch 工具链留待后续）

机制：`reload(name)` 内建，与 eval/exec 使用同一个能力门。`codes_` 是稳定数组且只增不减，重载把新版本
的代码追加在末尾：正在执行的帧和持有旧函数对象的闭包继续运行旧代码，通过命名空间发起的新调用使用新代码。
旧代码在进程结束前不回收，由 `reviews/issues/issue_475_reload_old_code_not_reclaimed_20261212.md` 跟踪。

reload 流程：

1. 入口校验：模块已加载、不是入口模块、有记录的源路径（原生模块与预编译模块拒绝）、模块体不在执行中
   （包括在模块体内部重载自己）。带初始化参数的导入没有缓存的命名空间，同样拒绝。
2. 编译：与导入路径共用同一个单文件编译函数，以入口目录为锚点，并把模块自己的目录加入导入搜索路径。
   编译失败抛可捕获的 RuntimeError，此时没有任何状态被改动。
3. 结构检查：在安装之前执行一次。新旧类逐个比较属性的名字和顺序、方法集合（双向比较，删除的方法同样
   拒绝）、访问器集合、weak 集合、继承链。任何变化都抛出引导错误 "changed structurally...requires a
   restart"，不安装。
4. 安装：追加新代码（LoadModuleCodes 完成下标重映射），把注册表、缓存和源路径映射指向新版本。重载时
   记录被移动的源路径键，回滚只恢复这些键。
5. 重新执行模块体：对已有的命名空间执行，命名空间对象不变。帧上设置 reloadPreserveState，
   SyncModuleAttr 对已有的名字不覆盖。模块体结束后，FinishReloadBody 把新定义的 function/class/graph
   写入命名空间。
6. 失败回滚：模块体抛出的异常在展开经过重载帧时触发 RollbackReloadBody，它恢复命名空间快照，并把
   注册表、源路径映射和缓存改回重载前的版本。模块不记入失败集合，之后仍然可以被导入。

以上各步对注册表、缓存、路径映射和 moduleInitPending_ 的改动都在 moduleImportMutex_ 下进行。

## 语义（SPEC §15.2 “模块热重载”）

- 返回值是模块的命名空间对象，与 import 绑定持有的是同一个对象。
- 函数、类、图的定义指向新版本。对已有的名字赋值时命名空间保留原来的值，赋值只在模块体的本次执行中
  生效；对新名字赋值时命名空间创建它。
- 只重载指定的模块，导入它的模块不重新执行。导入方通过命名空间调用函数时使用新代码；用 `import m.f`
  直接绑定函数值的导入方仍然持有旧的函数对象。重载前创建的实例继续使用重载前的方法。
- 模块级 for-in 的元素是块作用域绑定，循环结束后失效，不写入命名空间。

## 变更面

`coro_types.h`（reloadPreserveState 帧标志）、`vm.cc`（SyncModuleAttr 对已有名字不覆盖）、
`import.cc`（ReloadModule、CompileModuleSourceFile、CheckModuleStructureCompatible、FinishReloadBody、
RollbackReloadBody、RetireModuleFrame）、`eval.cc` 与 `coro/slice.cc`（模块帧退出统一调用
RetireModuleFrame）、`vm.h`（PopFrame 展开分支的重载回滚、PushFrame 复位 reloadPreserveState、
reloadSnapshots_/reloadOldBaseByNs_/reloadMovedPathKeys_）、`vm_exec.h`（intrinsicStackPreCleared_）、
`intrinsics.cc`（IntrReload 在压入模块帧之前弹出参数和内建槽，InstCallIntrin 的收尾据此跳过）、
`intrinsic.h`/`compiler.cc`/`intrinsics.cc`/`capability.h`（reload 内建与 Eval 能力门的注释）。

## 验证记录（macOS arm64，2026-12-12）

- `tests/module/hotreload/test_hot_reload_basic.al`：正常重载、返回值、状态保留、副作用再次执行、三种
  结构变化的拒绝、语句形式在循环中重复调用、未知模块和入口脚本的拒绝、模块体重载自己。
- `tests/module/hotreload/test_hot_reload_fault_isolation.al`：模块体抛出后的回滚、回滚后模块仍可导入、
  其他模块的源路径映射不受影响、命名空间引用的释放配对。
- `tests/SPEC/15_builtin_functions/2_builtin/test_reload_spec.al`：源文件不变时的重载语义。
- 两个 `tests/module/hotreload` 用例在测试脚本旁的临时目录中生成夹具，用子解释器运行，结束后删除临时
  目录，不改写任何被跟踪的文件。
