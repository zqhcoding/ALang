# Issue #495: [模块 API/中] 原生模块 C 接口重构为稳定的核心表与领域表

- **分类**: 模块 API（`lang/api/lang_module.h`、`lang/c/vm/module_api.cc`，以及全部原生模块）。
- **风险**: 中。改动面覆盖头文件、接口实现和 15 个原生模块里约 2900 处调用。接口版本号保持 1，下游按新头文件
  重新编译原生模块。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（开发方提出并实施，按阶段提交，待审计方验收）

## 现状（实测，2026-12-17）

- `lang/api/lang_module.h` 共 77 个函数指针，平铺在一个结构体里，没有分组。2026-11-19 到 2026-12-15 之间改了
  8 次，每次都在尾部追加入口。SPEC 写的是 73 个，已经过时。
- 结构体里有公开的数据字段：`namespaceObj`、`heapFrame`、`resumeContext` 和挂起错误的两个指针，模块代码直接
  读写它们。并行运行时每个线程使用一份结构体克隆（`CloneApiForThread`），17 个模块的结构体缓存了
  `LangModuleApi *`。
- 参数约定不一致：需要虚拟机的入口第一个参数是 `api`，纯打包值的入口（`MakeInt` 等）、事件循环入口和线程号
  查询不带 `api`。
- 错误通道有两套：抛出 C++ 异常的 `ThrowTypedError` 系列，以及经挂起错误槽上报的 `SetPendingError`。
- 容器操作按种类拆开：`ListAppend`、`DictPut`、`SetAdd`、`ListLen`、`ListGet`、`ListIter`、`DictIter`、
  `SetIter`、`GetAttr`、`SetAttr`、`SetAttrBorrow`。读取入口的事件语义不一致（#484、#496）。
- 事件循环入口不带句柄：`AddEventLoopTimer` 返回裸指针，`WatchFd` 对每个文件描述符只登记一个回调，
  `AddActivitySource` 和 `RemoveActivitySource` 是没有句柄的计数。
- 写入和调用的所有权语义并存：`Set` 类入口消耗传入值的引用，`CallModuleFunction` 借用实参。
- `RegisterObjectMethod` 有 117 处调用，其中 114 处在运行时给每个对象登记方法和 `__finalize`。

## 回归面

本单是重构，不是缺陷。回归面是 `tests/native_module/` 下的全部用例（接口契约的守卫，入口是
`tests/native_module/test_api_probe_contract.al`）和每个原生模块对应的测试类目。接口的读取语义由
`tests/native_module/test_api_probe_container_observe.al` 守卫。

## 目标

1. 核心表冻结。核心表有 41 个函数指针，外加结构体开头的 `structSize` 和 `version`。新能力优先用标志位和
   选项结构体表达，其次在领域表内追加，不再向核心表加入口。
2. 按领域分表。事件循环、协程、虚拟机环境、执行治理、调试各有一张表，表的开头是长度前缀。
3. 统一约定。所有函数指针和回调的第一个参数是 `api`；可失败的入口返回状态码，结果经输出参数给出；原生
   函数的签名带 `void *data`；值在原生调用期间是借用。
4. 通用容器协议。`ContainerKind`、`Len`、`Get`、`Set`、`Has`、`Delete`、`Iter`、`Next`，键和值都是
   `LangSlot`。读取的默认语义是交给 ALang 代码：发读取事件，并向子容器传播观察器。模块自己消费元素的遍历
   使用 `LANG_READ_CONSUME` 标志，只发事件。
5. 错误通道统一为状态码加挂起异常，原生模块不再依赖跨越模块边界的 C++ 异常。
6. 模块用 `RegisterFunctions` 按表注册函数。方法用 `NewFunction` 创建函数值，再存为对象的属性。

## 新旧入口对照

| 旧入口 | 新入口 |
|---|---|
| `RegisterFunction`、`RegisterObjectMethod` | `RegisterFunctions`；方法用 `NewFunction` 加 `Set` |
| `MakeObject`、`MakeList`、`MakeDict`、`MakeSet` | `NewContainer(kind)` |
| `ListAppend`、`DictPut`、`SetAdd`、`SetAttr`、`SetAttrBorrow` | `Set` |
| `ListLen`、`ListGet`、`GetAttr` | `Len`、`Get`、`Has` |
| `ListIter`、`DictIter`、`SetIter` | `Iter`、`Next` |
| `GetContainerKind` | `ContainerKind` |
| `MakeFunction`、`CallFunction`、`FreeFunction`、`CallModuleFunction`、`EnsureNativeModuleLoaded` | `Call`、`Retain`、`Deref`、`Release`、`GetExport` |
| `RetainObject`、`ReleaseObject` | `Retain`、`Release` |
| `ThrowTypedError`、`ThrowTypedErrorEx`、`SetPendingError` | `RaiseError`、`PendingError` |
| `CoroBlockWithCleanup`、`CoroBlockWithAbandon` | `Park` |
| `CoroUnblock`、`CoroUnblockByContext` | `Wake` |
| `CancelStagedNativeWake` | `CancelWake` |
| 数据字段 `namespaceObj`、`heapFrame`、`resumeContext`、挂起错误的两个指针 | `Receiver`、`Module`，以及协程表的 `Frame`、`ResumeContext`；挂起错误移到虚拟机内部 |
| `AddActivitySource`、`RemoveActivitySource`、`WatchFd`、`UnwatchFd`、定时器、`Post` 系列 | 事件循环表的 `Open`、`Close`、`Post`、`RunOnce`、`Stop` |
| `MakeNativeIterator` | `NewIterator` |
| `SpawnFunctionCoro` | `Spawn` |
| `IsVmShuttingDown` | `IsShuttingDown` |

## 实施顺序

每个提交之后全树可构建，相关类目的聚焦测试通过，SPEC 的中英文同步修改。

1. 结构与注册：增加 `structSize`；删除公开的数据字段，改用 `Receiver` 和 `Module`；新建调试表和虚拟机环境表；
   模块改用 `RegisterFunctions` 按表注册。
2. 事件循环句柄表：`Open`、`Close`、`Post`、`RunOnce`、`Stop`，句柄种类有定时器、文件描述符和活动源。
3. 通用容器协议：`ContainerKind`、`Len`、`Get`、`Set`、`Has`、`Delete`、`NewContainer`、`Iter`、`Next`，
   删除按种类拆开的旧入口。
4. 统一约定：其余入口改为 `api` 首参，可失败的入口返回 `LangStatus`。
5. 函数值：原生函数签名改为 `(api, data, args, argc)`，新增 `NewFunction`，删除 `RegisterObjectMethod`。
6. 错误通道：新增 `RaiseError` 和 `PendingError`，删除 `ThrowTypedError`、`ThrowTypedErrorEx` 和
   `SetPendingError`。
7. 所有权与调用：借用模型，`Retain`、`Release`、`Deref`，`OpenScope` 和 `CloseScope`，`Call` 和 `GetExport`。
8. 原生数据：`Wrap` 和 `Unwrap`，模块不再用属性存放原生指针。
9. 协程表定稿：`Park` 使用带长度前缀的选项结构体，`Wake`、`CancelWake`、`ResumeContext`、`Frame`。

## 未纳入本轮的候选项及其后续结论

- `LangSlot` 改为不透明句柄：不采纳。`LangSlot` 保持现有布局与大小，并写入接口扩展规则：新的值种类只增加类型码，载荷放在现有的联合体里（接口定版修订，2026-12-24）。
- 原生类：已实现，形态是「ALang 声明加原生绑定」。类在 ALang 源码里声明，原生模块用 `BindMethod` 与 `BindConstructor` 把原生函数绑定到类上。编译器在编译期读取基类的属性表，只在运行时注册的类对它不可见，所以模块不能单方面注册一个可被继承的类。旧的插件接口（`lang/api/lang_native_class.h` 与 `AL_NATIVE_CLASS_PATH` 扫描）随之删除。
- 重复定时器等事件循环扩展：未实现。类型化的 `OpenTimer`、`WatchFd`、`OpenActivity` 与带 `structSize` 的选项结构体是后续追加字段的位置。
- `Call` 支持关键字实参：已实现，入口是 `CallEx`（选项 `LangCallOpts` 携带接收者与关键字参数）。
- Windows 上的复验仍需审计方在 Windows 构建机上执行：接口定版修订把头文件改为合法 C11 并把导出宏改名为 `LANG_EXPORT`，这两项同样待复验。

## 修复记录

见 `reviews/issues/tofix_issue_495.md`，每个提交完成后追加一段。
