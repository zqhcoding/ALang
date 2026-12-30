# tofix_issue_458 — 模块热重载落地

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: open（2026-12-10 开发方实现；2026-12-12 按审计意见修订；2026-12-14 需求方验收退回：进程内的文件变更通知没有交付，见需求单"验收意见"一节；2026-12-14 开发方交付进程内文件变更通知 fs.watch/fs.waitChange/fs.unwatch；2026-12-15 需求方复验退回：fs.watch 的能力门是空操作，见下"复验退回与修复"一节；2026-12-15 开发方修复门控并交付多监视与 reload 路径形式，见下"多监视与 reload 路径（2026-12-15）"，待需求方复验）
- **对应需求单**: `reviews/issues/issue_458_module_hot_reload_20261210.md`

## 多监视与 reload 路径（2026-12-15）

按需求单"补充说明（不阻塞验收）"与本轮验收实测发现交付，语义经需求方逐项确认。

- **多监视并存**：取消"同一进程同时一个活动监视"的限制。每个监视一个后端状态对象和一个 detached
  监视线程（线程退出时自行释放状态，只持有 id 与函数指针，不接触 VM 对象）；POSIX 每监视一个
  kqueue/inotify fd，Windows 每监视一个线程等待各根目录的 overlapped RDCW 完成事件加停止事件
  （单监视最多 62 个路径，超过抛 `OSError`）。`fs.watch([path, ...])` 用一次调用登记多棵树返回一个
  id：任一路径不存在整体不登记（`FileNotFoundError`），嵌套与重复路径去重；`fs.waitChange([id, ...])`
  在多个监视上等待，任一到达即返回路径，其中一个 id 被 unwatch 时等待者以 void 被唤醒、其余 id
  继续有效。
- **进程退出清理**：fs 模块的 shutdown sweep（命名空间 `__finalize`）停止全部监视并唤醒挂起的等待者；
  监视线程在后端 stop 标志置位后不再触碰 VM 状态（`BackendArrived` 先查 `IsVmShuttingDown` 探针，
  函数指针与 api 在模块 init 时捕获）。`tests/fs/test_fs_watch_shutdown.al` 守卫带活动监视与挂起
  等待者的退出。
- **macOS 目录快照**：目录结构变化不再报告目录加全部直接子项，而是对比登记时与事件时的目录快照，
  只报告实际新增、删除、修改的子项；对比无差异（一个批次内消失的瞬态变更）时报告目录路径本身。
  树内新建的普通文件自动纳入 vnode 监视（此前新建文件的内容写入不可见，旧实现靠目录事件的噪音
  掩盖）。`tests/fs/test_fs_watch_dir_snapshot.al` 守卫三个场景。
- **reload 路径形式**：`reload` 接受 `.al` 源文件路径（绝对路径，或相对进程工作目录的路径），解析在
  导入锁内进行：先按模块名精确命中；未命中且参数像路径时按记录的源文件匹配；字面 `..` 段的导入名
  （`../ext/plug`）按入口相对名解析。修复了两处既有缺陷：规范名含 `/` 的模块（`sub/lib`、
  `__alc_parent_dir__/lib`）此前被误读为路径而无法重载；`PreLoadModules` 此前对入口目录之外与
  `--code` 入口下的模块不记录源路径，这些模块现在按模块代码对象自带的规范文件路径记录，路径形式
  与规范名形式均可重载。裸模块名未命中时再按 `import` 的同一规则解析（入口文件所在目录，再模块
  搜索路径）：经 `AL_MODULE_PATH` 导入的模块可以直接 `reload("plug")`，`--code` 入口下的源模块
  可以按裸名重载。`tests/module/hotreload/test_hot_reload_by_path.al` 与
  `test_hot_reload_code_entry.al` 覆盖各形式。
- **批次合并**：连续到达的相同变更路径在待取队列中合并为一条（上一版实现没有去重，SPEC 已声明去重）。
- **等待生命周期修复**：到达唤醒的恢复路径此前不删除超时定时器，定时器随后在已释放的等待上下文上
  触发（大目录下的事件数量变化使既有潜伏缺陷暴露为 SIGSEGV）；恢复与注册失败两条路径均先删除定时器。
- **ABI 增补**：`lang_module.h` 新增 `ListLen`/`ListGet`（fs.watch 列表形式读取参数所需，提交内说明）；
  fs.watch 的能力门对列表形式展开每个路径逐一按 fs.read 判决，门控矩阵新增列表形式两行
  （整列表授权通过、deny 一个根整体拒绝）。
- **fs.listDir 顺带修复**：`readdir` 在大目录上遇到 EINTR 直接报错（opendir 路径已有 EINTR 重试），
  补上同样的重试；TSan 轮的强制并行轮由此前的瞬态失败转为稳定。
- SPEC_zh §16.7 表行与 §16.7.1 重写（多监视、列表形式、快照粒度、退出清理、Windows 上限）；
  SPEC_en 补上此前缺失的 fs.watch 表行与 §16.7.1。SPEC §15.2 写明 reload 的两种参数形式与解析顺序，
  错误表新增"路径不对应任何已加载模块"一行。`tests/fs/test_fs_watch_wait.al` 的"二次 watch 拒绝"
  一节改写为"多监视并存"（原断言的契约按需求方向更新），新增 `test_fs_watch_multi.al`；
  `tests/SPEC/16_stdlib_modules/7_fs/test_fs_watch_spec.al` 与门控矩阵覆盖列表形式。
- 验证：macOS 上 fs/module/hotreload/exception 等类别聚焦四轮全绿（含 SPEC、UT、mem、cache 子套件）；
  ASan 构建复跑全绿；TSan 构建（本地门补丁，按 `docs/agents/tsan.md`）fs+hotreload+exception 三轮
  无竞争报告。Linux 主机：七个分类四轮全绿（247x4），SPEC、单元测试与缓存子套件通过；mem_suite 的
  `bigstring_container_churn` 超出 240 秒用例预算为该主机的既有形态（改动前的基线树同机单独运行
  264 秒，同样超出预算；本次树单独运行 263 秒，用例本身通过无泄漏）；此前立单的 Linux 异常内存用例
  （exception_churn、exception_rethrow）本轮为 PASS。Windows 主机：fs、module、module/hotreload、
  exception、error、native_module 六个分类四轮全绿（239x3 加 stress 25），门控矩阵为 POSIX 专测
  不适用。三平台的验证均以 bundle 方式在各自检出上应用提交、构建并恢复原分支。

## 设计（进程内文件变更通知，2026-12-14 补齐）

需求单验收意见要求进程内的变更事件源（命令行 --watch 满足不了长期运行的交互进程）。交付形态采用验收
意见允许的"恢复正在等待的协程"形态：

- `fs.watch(path)`：在路径的目录树上登记递归监视，返回监视 id。OS 通知机制驱动（Linux inotify、
  macOS kqueue EVFILT_VNODE、Windows ReadDirectoryChangesW），不用轮询。能力门：登记时探测路径
  元数据，按 fs.read 判决（VM 分发层的 (module, function) 名单，未授权抛 `CapabilityError`）。
  同一进程同时一个活动监视。
- `fs.waitChange(id, timeoutMs=void)`：挂起调用协程（`CoroBlockWithAbandon` 的原生 park，超时用
  事件循环定时器），变更发生时在 VM 线程恢复（`CoroUnblockByContext`，后台线程经
  `PostEventLoopCallback` 投递）并返回变更路径；超时或 unwatch 返回 void。无等待者时到达的路径
  积累在监视上，下一次 waitChange 立即返回。
- `fs.unwatch(id)`：停止监视并释放资源，唤醒所有挂起的等待者（返回 void）。
- **回调不能从事件循环 drain 直接调用**：drain 执行时协程可能阻塞在无帧上下文（实测 SIGSEGV），
  ALang 回调只能在有协程帧的上下文运行——因此原生层交付"恢复等待者"形态，回调形态由调用方
  （协程循环里 waitChange 后调用自己的回调）组装。
- **空闲豁免**：事件循环新增 activity-source 计数（`LangEventLoopAddActivitySource`/
  `RemoveActivitySource`，lang_module.h 的功能性 ABI 增补，提交内说明）；存在活动监视时
  `HasWatchers` 为真，空闲泵检测（SPEC §19.3.1）不判卡死。
- **批次合并**：同一批次内按变更路径去重（先写临时文件再改名一类的多事件合并为一条回调）。
- **目录删除**：报告该目录路径后该目录不再产生事件，监视 id 有效，unwatch 返回 true。
- Windows 的 WSAPoll 不能等待非 socket 句柄：后端线程阻塞在 per-directory 的 overlapped
  RDCW 上（WaitForMultipleObjects，200ms 轮转保证停止延迟），变更经投递到 VM 线程。

端到端守卫 `tests/fs/test_fs_watch_wait.al` 由独立子进程创建文件，等待方必须在超时前收到文件的实际路径。
同一守卫还检查已有文件修改、无等待者时的队列、超时、unwatch 唤醒、未知 id 和多监视并存。
独立进程用例及目录快照、多监视、退出清理用例在 macOS arm64、Linux x86_64 和 Windows x64 的 Release 构建中均通过三种调度模式。

Linux 强制并行轮曾漏报文件删除。复核发现，检查待取队列与登记等待者分别持有同一把锁，事件可能在两次加锁之间进入队列，使等待者一直等到超时。两步现已合并。事件、取消监听及超时在同一把锁下决定由谁完成等待，且只在协程完成停放登记后投递唤醒。修复后 Linux 强制并行的目录快照用例连续通过十次。

## 复验退回与修复（门控缺陷，2026-12-15）

需求方复验结论：fs.watch 的能力门是空操作。实现传入的能力名 "fs" 不在已登记能力名表
（fs.read/fs.write/net.connect/net.listen/env.*/run.spawn/native.load/eval/signal/exit.handler/
terminal/gc.collect）中，判决引擎对未登记名按既有契约放行，检查没有产生任何拒绝。

修复（对齐 fs 模块其余函数的单一门控层架构）：

- VM 分发层的 (module, function) 名单把 "watch" 归入 fs.read 元数据读取族（与 exists/stat 同层），
  在原生函数体之前判决：未授权抛 `CapabilityError`，`--allow-fs-read` 放行，`--deny-fs` 优先，
  范围外的授予拒绝。
- 删除 FsWatch 里的显式 EnforceCapability 调用（能力名错误，且与名单层重复）。
- 模块侧 EnforceCapability API 对未登记能力名响亮抛 TypeError；查询侧 CheckCapability 保持宽容
  （allow/deny 探测语义）。传错能力名当场暴露，不再静默空操作。
- fs.waitChange/fs.unwatch 不接触路径元数据，不加门。

守卫：`tests/SPEC/20_governance/3_capability_gates/gate_sidefx_child.al` 增加 fs.watch 分支
（child 内 unwatch 清理），门控矩阵 `test_capability_fs_gate_matrix.al` 新增四行：无授权拒绝
fs.read、`--allow-fs-read` 放行、deny 优先、外部授予拒绝。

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

## 2026-12-19 退回原因复核（开发方）

需求方 2026-12-14 验收退回的唯一未过项是"进程内的文件变更通知没有交付（fs 无监听函数）"。该前提已不再成立：fs.watch 已交付（`modules/fs/fs_watch.cc`，三平台 OS 通知后端，递归监视、变更路径上报、20ms 批间隙合并、CapabilityError 门控、注册监视计入空闲唤醒豁免，SPEC §16.7 中英文均已写明），端到端用例 `tests/fs/test_fs_watch_wait.al` 以另一进程写文件、等待方在超时前收到变更路径，三平台证据见 `docs/agents/baselines.md` 的 2026-12-18 三平台轮记录。fs.watch 的合并窗口缺陷由 #521 重做修复（`tofix_issue_521.md`）。reload 本体此前已核对通过的部分不变，待需求方复验。

## 审计方验收记录（2026-12-30）

模块热重载守卫 `tests/module/hotreload/test_hot_reload_basic.al`、`test_hot_reload_by_path.al`、`test_hot_reload_fault_isolation.al` 直跑通过；发现单的七条验收意见逐条满足。
