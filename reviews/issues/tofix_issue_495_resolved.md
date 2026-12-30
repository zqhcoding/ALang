# tofix_issue_495 — 原生模块 C 接口重构为稳定的核心表与领域表

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方实施，按阶段提交，待审计方验收）
- **对应单**: `reviews/issues/issue_495_module_api_redesign_20261217.md`

## 修复记录

每个提交完成后追加一段，写明改动、迁移量和验证结果。尚未开始的阶段不记录。

### 结构与注册（实施顺序第 1 项，2026-12-17）

- 公开的 `LangModuleApi` 只剩 `structSize`、`version` 和 55 个函数指针，数据字段（虚拟机指针、
  命名空间、协程帧、恢复上下文、待抛错误）全部移入虚拟机私有的 `ModuleApiState`，下游不再
  见到这些字段。下游在使用前检查 `structSize` 是否匹配。
- 新增 `Receiver(api)` 与 `Module(api)` 取代命名空间对象字段；协程、调试、虚拟机环境三组入口
  分别收进 `LangCoroApi`、`LangDebugApi`、`LangVmApi`，核心表新增 `Coro`、`Debug`、`Vm` 三个
  取表入口，领域表同样以 `structSize` 开头。`SetResumeContext` 进入协程表，满足 http 模块在同
  一次调用里清除恢复上下文重新挂起的需求。协程入口沿用旧名，定名留到协程阶段。
- 注册方式改为 `LangFunctionReg` 数组加 `RegisterFunctions`：每个模块一张静态函数表，参数名
  数组随表上提为常量，运行期逐项注册，空名字与重名分别报错；旧的 `RegisterFunction` 从公开
  表删除。
- 迁移量：虚拟机侧 `module_api.cc`、`vm.h`、`call.cc`、`eval.cc`、`fused.cc`、`gc_destroy.cc`；
  15 个内置模块及 Windows 适配文件；`tests/native_module` 两个测试模块；`tests/ut/resume_free`
  的桩；`lang/lsp/gen_stubs.cc` 的录制桩（补上 `Receiver`/`Module` 的空上下文返回）。
  探测模块新增 `structSize` 匹配守卫。SPEC 中英文第 22 章同步改写（入口表、领域表、调用上下文、
  注册示例），AGENTS.md 的接口头规则同步更新。

## 验证记录（macOS arm64，2026-12-17）

- 全量增量构建与 `tests/native_module/build.sh` 通过（`-Wall -Werror`）。
- `bash tests/run.sh --fresh --only native_module,native,debug,sys,re,pty,os,http,socket,fs,time,
  json,math,array,signal,path,codec,lsp,eventloop,module,logging,module_dedup,safety,io
  --with-suites`：主轮 548/548（含 SPEC 450/450、C++ 单测与内存套件）、单 worker 轮 514/514、
  强制并行轮 513/513、压力轮 137/137，无跨轮不一致。

### 事件循环句柄表（实施顺序第 2 项，2026-12-17）

- 新建第四张领域表 `LangLoopApi`（5 个入口：`Open`/`Close`/`Post`/`RunOnce`/`Stop`），核心表
  删除 `PostEventLoopCallback`、`AddEventLoopTimer`、`DelEventLoopTimer`、`StopEventLoop`、
  `ProcessPosts`、`WatchFd`、`UnwatchFd`、`AddActivitySource`、`RemoveActivitySource` 九个入口，
  新增 `Loop` 取表入口，核心表从 55 个函数指针收敛到 47 个。句柄种类 `LANG_LOOP_TIMER` /
  `LANG_LOOP_FD` / `LANG_LOOP_ACTIVITY` 各带以 `structSize` 开头的选项结构体。
- 句柄层实现在虚拟机侧、内部 `lang::WatchFd`/`AddTimer` 之上：每个被监视的 fd 维护一张监听者
  表，向循环只登记一个回调并向表内所有句柄分发，列表清空调 `UnwatchFd`；掩码取监听者并集，
  扩缩都走内核 rebind；同一 fd 可叠多个句柄。监听者用快照加引用计数派发，`Close` 对在途派发
  安全。实现中发现并修掉一个死锁：工作线程持锁调用 `UnwatchFd` 等待在途派发、而循环线程正在
  派发的回调又要拿同一把锁——修复为内核调用一律不持有任何锁，注册簿记由数据锁内的掩码推进
  串行化。
- 所有循环回调（定时器、fd、投递）改为 api 首参，`api` 是 `Open`/`Post` 时捕获的指针值。
  句柄只在 `Close` 释放：已触发的一次性定时器仍持有句柄，等待方在上下文销毁或取消时关闭；
  为此 os/http/socket/fs/time/signal 六个模块的句柄字段全部原子化，关闭一律用
  `exchange(nullptr)` 抢占，防止双关闭双重释放（旧入口 `DelTimer`/`UnwatchFd` 幂等，新句柄
  不幂等，这一纪律是迁移必须项）。`CoroCompletionHub` 改为捕获循环表指针，投递与定时器包装
  成 api 首参回调，探测定时器触发后自释放。
- 迁移量：虚拟机侧 `module_api.cc` 句柄层；socket（监听/连接/收发/UDP/回显全部经句柄层）、
  http、fs（waitChange 定时器与 watch 活动源）、time、os、signal（经 hub）；时间/os/http 三
  个 calloc 分配的上下文结构改 `new` 加默认成员初始化以容纳原子句柄；LSP 录制桩加
  `LangLoopApi` 空表；探测模块的 `structSize` 守卫扩展到 `LangLoopApi`。SPEC 中英文第 22 章
  同步改写（领域表四张、句柄种类与回调契约、22.9 示例），AGENTS.md 领域表清单加入
  `LangLoopApi`。

## 验证记录（macOS arm64，2026-12-17，事件循环段）

- `bash tests/run.sh --fresh --only native_module,native,socket,fs,http,time,os,pty,signal,
  eventloop,coroutine --with-suites`：主轮 481/482、单 worker 轮 447/448、强制并行轮 447/447、
  压力轮 323/324。仅存两处失败均与本次改动无关：
  SPEC 的 `13_module/1_import/14_self_reference_on_import_path` 是上游已立的 open 缺陷单
  `reviews/issues/issue_506_imported_module_self_reference_closure_identity_20261217.md` 的
  预期红守卫（上游 master 同样失败）；`coroutine/test_co_generator_reentry_cancel` 仅压力轮
  失败，在不含本阶段改动的基线提交上同样复现（压力环境 6 轮 3 败），为更早会话取消阀测试的
  既有压力时延抖动，非本次引入。
- `test_recv_on_peer_reset`（80 连接快速重置风暴）与 `test_co_socket_close_wake_race` 在修复
  死锁与双关闭后连续多轮通过；两测试即本次发现问题的复现用例。

## 修复记录（macOS arm64，2026-12-17，容器协议段）

- 核心表容器入口从 13 个按种类专用的函数（`MakeList`/`MakeDict`/`MakeSet`/`ListAppend`/
  `DictPut`/`SetAdd`/`ListLen`/`ListGet`/`MakeNativeIterator`/`ListIter`/`DictIter`/`SetIter`/
  `GetContainerKind`）收敛为一套通用容器协议 10 个入口：`NewContainer`（按种类码建空容器）、
  `ContainerKind`、`Len`、`Get`、`Set`、`Has`、`Delete`、`Iter`、`Next`、`NewIterator`。核心表
  从 47 个入口降至 44 个。种类码 `LANG_CONTAINER_NONE/LIST/DICT/SET` 与读写标志
  `LANG_READ_HAND_OUT/CONSUME`、`LANG_SET_PUT/APPEND/BORROW` 以头文件顶部宏定义；list 的
  key 是下标、dict 的 key 是键名、set 的 key 与 value 都是成员、plain object 的 key 是属性名。
- 读取语义：`Get`/`Iter`/`Next` 按读标志触发观察事件——交出（hand-out，默认）复制值并传播
  观察器，消费（consume）只记事件并把条目留给回调写回；写路径 `Set` 默认消费调用方 pin
  （容器内存独立引用），`LANG_SET_BORROW` 保留引用供 `Receiver` 裸借用，`LANG_SET_APPEND`
  走列表追加（key 忽略，惯用 `MakeVoid()` 占位）。
- 原生迭代器改为 api 首参回调对（next/destroy）：`NewIterator(api, ctx, next, destroy)`
  包装为惰性迭代器，for-in 与 `Next` 都可消费；fs.walk、re.findIter、file 迭代、探测模块的
  12 个回调全部重签。VM 侧迭代器结构新增 `consumeReads` 标志承载消费语义。
- 迁移量：18 个内置模块适配与注册文件约 327 处调用改写；38 处迭代回调改为 `Iter`/`Next`
  循环；LSP 录制桩补容器入口；`tests/native_module` 两个测试模块同步。SPEC 中英文同步改写
  （入口表容器协议行、22.4/22.5 示例、观察事件表、迭代器槽位说明、核心表计数 44）。
- 验证中发现并修掉一个泄漏：Next 初版把交接键值定为调用方持有，迁移代码按旧回调习惯从不
  释放，嵌套容器对象 pin 全部滞留（mem 套件 bigstring_container_churn 报 2.2GB 未释放）；
  本地持有的 Iter() 句柄同样无人释放。改为回调作用域纪律：Iterator 持 pending 键值，Next
  推进时释放上一次交接，调用结束清扫释放未消费迭代器及其 pending，析构兜底；被返回给 VM
  的迭代器经既有消费路径跳过。修复后该测试 PASS，聚焦套件 21 类目四轮加套件全绿
  （主轮 680/680 含 mem 套件；单 worker 646/646；并行 645/645；压力 323/324，唯一失败为
  既有 stress 时延抖动 test_co_generator_reentry_cancel，基线提交同样复现；GC 三轮 87/87）。

## 修复记录（macOS arm64，2026-12-17，属性并入协议段）

- 对照新旧入口表补齐容器协议的收尾：删除 `GetAttr`/`SetAttr`/`SetAttrBorrow`/`MakeObject`
  四个入口，核心表 44→40。plain object 经 `NewContainer(api, LANG_CONTAINER_NONE)` 创建，
  属性以属性名作 key 经 `Get`/`Set` 读写（`Get`/`Has`/`Delete` 已有属性臂，`Set` 补齐；属性
  写不发观察事件，与既有 `SetAttr` 行为一致；借用写语义并入 `LANG_SET_BORROW`）。
- 迁移 269 处调用（19 个模块与测试文件，cm.al 的 generic 命令扩展四个分支），旧入口的
  容器参数是裸 `void*`，协议入口需要 LangSlot，各文件加 `ObjSlot` 借用包装（容器参数从不
  被消费，不取 pin）；pty 经 `pty_util.h` 共享 inline 版。`tests/ut/resume_free` 的桩改用
  `Get`/`Set` 形态；LSP 录制桩清 4 个旧桩。
- SPEC 中英双语清理全部旧入口引用（入口表、22.4/22.5/22.7/22.8 示例、观察事件表、线程
  安全清单、核心表计数 40）。
- 验证：聚焦套件 21 类目四轮加套件，主轮除 `ut/resume_free`（本轮漏迁移的桩，已修复）外
  全绿，mem 套件 PASS；修复后续跑 7 轮全绿（1668/1668、1634/1634、1633/1633、324/324、
  GC 三轮 87/87），守卫与合同测试 exit=0。

## 修复记录（macOS arm64，2026-12-18，统一约定段）

- 剩余非 api 首参入口清零：核心表 `MakeInt`/`MakeFloat`/`MakeBool`/`MakeString`/`MakeVoid`/
  `MakeBytes`/`MakePtr` 与虚拟机表 `GetCoroutineId`/`GetThreadId` 全部加 api 首参，正则迁移
  28 个源文件约 1841 处（模块、测试模块、VM 内部直调、LSP 与 resume_free 桩签名、SPEC 双语
  示例），一处 lambda 别名参数（`api2`）正则漏网手工补齐。
- 定义 `LangStatus` 五值（`LANG_OK`/`LANG_INVALID_ARG`/`LANG_TYPE_ERROR`/`LANG_ERROR`/
  `LANG_EXCEPTION_PENDING`）；`MakeFunction` 改为 `LangStatus(api, funcSlot, LangSlot *out)`
  （非函数槽返回 `LANG_TYPE_ERROR`），9 处调用点手工迁移。
- 原生函数返回值保持 `LangSlot`；`CallFunction`/`CallModuleFunction`/`RegisterFunctions` 的
  失败通道是 C++ 异常/初始化语义，留到错误通道阶段统一转换。
- 验证：聚焦套件 21 类目四轮加套件，主轮 679/680、单 worker 646/646、并行 645/645、压力
  324/324、GC 三轮 87/87；唯一失败 mem 套件 `string_join` 在隔离 A/B 复跑（基线提交与本次
  二进制）与整套 mem 套件复跑（30/30）均 PASS，判定为套件内环境性瞬态而非回归。守卫与
  合同测试 exit=0。

### T3c 错误通道

- 新增 `LangErrorInfo`（structSize 前缀：类型名 + 消息 + 扩展属性数组）与
  `RaiseError(api, info)`、`PendingError(api, out)`；删除 `ThrowTypedError`、
  `ThrowTypedErrorEx`、`SetPendingError`。核心表 40→39。
- `RaiseError` 存储挂起报告（扩展属性复制进状态自有存储，报告存活过原生函数返回），
  VM 在原生调用完成边界消费并以等价类型化异常抛出（`RaisePendingNativeError` 助手，
  CallNative 与 CallMethod 两条边界共用；属性经 `ExceptionAttrValue` 附加，
  SystemExit 在能力门下保持不可捕获）。
- 嵌套调用纪律：`CallFunction`/`CallModuleFunction` 捕获 ALang 异常转为当前调用的挂起
  报告（模块经 `PendingError` 取出），并保存/恢复外层已挂起的报告（外层优先）；
  挂起槽的类型名/消息增加 owned 字符串存储承接异常转换。
- 554 处报错调用迁移为每文件 `RaiseErr`/`RaiseErrEx` 助手；审计确认全部为
  "报错后立即返回"形状（errno 分类链的链尾均有 return，仅 2 处预处理行误报）；
  抛出式辅助函数（ThrowFsError 族等）沿用原语义——报错后调用方即返回。
- array 的 `apply` 用户回调错误从 try/catch 改为 `PendingError` 检查 + 原样重报
  （类型与消息不被 TypeError 掩盖）；json 编码器的 catch(...)=纯 C++ 防御（无 ALang
  调用），保留；resume_free UT 的错误用例从 catch(ResumeThrow) 改为 PendingError 断言。
- gen_stubs 与两个测试模块同步；SPEC §22 中英文重写错误处理节并删除"模块必须与 VM
  同编译器家族"约束（无异常跨界后不再需要）。
- 实现期发现并修复的三个正确性问题（均已加测试覆盖或由现有测试守卫）：
  1. 挂起字符串悬空：`RaisePendingNativeError` 先 `ClearPendingError` 再从借用指针
     构造异常，读到的全是空串（`RuntimeError` 空消息、类型名丢失）；`PendingError`
     取出侧同样在清除后交出悬空指针。修复为先搬移/复制 owned 字符串再清除；取出侧
     改为 thread_local 稳定副本，`PendingError` 的借用窗口改为"下一次 PendingError
     调用或本线程下一次 VM 调用入口"。
  2. 报错后继续执行：抛出式辅助函数改为报告式后，靠抛出中止的控制流失效——
     copyTree 递归步行器在报告符号链接环（ELOOP）后继续递归直至栈溢出（SIGSEGV）、
     写配额检查报告后继续写盘、http 校验助手报告后继续发起传输（DnsError 覆盖
     ValueError）、math 参数助手返回 0 哨兵被后续域检查覆盖（TypeError 变
     ValueError）、json 编码深度护栏报告后继续递归。修复：copyTree 四个步行器与
     `FsCheckWriteBudget`、math `GetNumArg`/`GetIntArg`/`GetNumList`/`RequireNonEmpty`、
     http 四个校验助手全部改为返回状态（bool + 出参），全部调用方报错即返回；
     `ParseMethodArgs` 的形状错误改为就地报告，外层不再用通用 TypeError 覆盖；
     json 深度护栏补 `return`。21 个 `Throw*` 助手整体更名为 `Raise*`（不再抛出，
     名称与语义一致），探针模块 `throwPlain/throwTyped/throwEx` 更名为
     `raisePlain/raiseTyped/raiseEx`。全库审计脚本（else 分支与预处理行感知）复核
     226 处调用点均为报错即返回形状，其余 10 处为助手尾部/预处理误报并逐一人工核实。
  3. 原生值抛出保真：嵌套 ALang 调用抛出裸值（`throw "str"`）经挂起报告转换后，
     边界重抛的 `RuntimeError` 把裸值变成异常对象（catch 绑定异常而非原值）。
     修复：状态新增 `pendingErrorPayload` 槽承载裸值（可清扫类型加临时根，清除时
     解根），边界重抛时经 `Exception::setPayload` 重新挂载，处理机搜索按原值绑定；
     类型化异常实例仍走类名/消息/属性转换路径。

### T4a 所有权与调用

- **借用模型。** 原生调用期间，模块持有的每个 LangSlot（实参、Get/Next 结果、Call 结果、
  Make* 结果）都是调用作用域的借用，由调用结束清扫统一释放；模块的持久引用只能通过
  `Retain` 获得。VM 侧操作全部自取引用：对象/迭代器/函数槽非消耗转换（VM 值自加引用，
  函数引用不再消耗），字符串/字节槽保持「转换即释放」的一次性语义；`Set` 存储时
  VM 自取引用、不再消耗调用方 pin，`LANG_SET_BORROW` 随借用模型退役（裸借用存入接收者
  的多释放隐患按构造消除）；`Call`/`Spawn` 实参经 `CloneLangSlotArg` 深拷贝（拷贝自持
  新鲜暂存，调用方槽保持有效）；直接返回 `args[i]` 合法（对象/迭代器/函数为借用交接，
  VM 值自持引用；字符串/字节实参槽在返回转换中被消费，释放按资源指针去重防双释放）。
- **交接登记表。** 边界清扫从分散的字符串集/迭代器表/实参数组统一为每作用域交接登记表：
  所有 VM→模块交接（Make*、Get/Next、Call 结果、实参交接）登记进当前作用域，调用结束
  （或 CloseScope）统一释放；`s_freedLangResources`、`s_langSlotOwnedStrings`、
  `s_callScopeIterators` 收敛进该登记表（防双释放按资源指针去重）。
- **引用。** `Retain(api, slot)` 给 GC 背书的值加一枚模块自有引用并登记进持久 pin 注册表
  （GC 根），存活跨调用；`Release(api, slot)` 按值计数减引用；`Deref(api, slot, out)`
  交还一枚模块自有引用、取回同一值的调用作用域借用（把保留值干净地返回/存储）。
  三个入口取代 `RetainObject`/`ReleaseObject`（两种语义合一）与 `MakeFunction`/
  `FreeFunction`（函数槽直接 Retain，`Call` 直接收函数槽）。
- **作用域。** `OpenScope`/`CloseScope` 记录/回卷交接登记表水位：一次调用里创建大量值的
  模块（典型 `json.loads`）按批提前释放内部值，避免内存峰值翻倍。
- **调用。** `Call` 取代 `CallFunction`；`GetExport(api, moduleName, funcName, out)` 取代
  `EnsureNativeModuleLoaded` 与 `CallModuleFunction` 的查找半边（按需加载模块，返回函数
  槽借用，失败走状态码 + 挂起 ImportError）；`SpawnFunctionCoro` 更名 `Spawn`，完成回调
  首参加 `api`。

验证：ASan 构建、`tests/gc/mem_suite`、native_module、json、http、array 类目。

#### T4a 实现修正（实现期间实测纠正设计）

- **实参深拷贝恢复。** 设计稿写「`Call` 不再深拷贝」，实现期间发现字符串/字节暂存
  仍是消耗式转换（延迟释放会撕裂分配器与 GC slab，见下），`Call` 的实参转换会把
  调用方的字符串暂存消耗掉，复用同一槽的第二次调用读到已释放内存。最终 `Call` 与
  `Spawn` 均经 `CloneLangSlotArg` 深拷贝实参（拷贝自持新鲜暂存，调用方槽保持有效）；
  `CloneLangSlotArg` 恢复并登记进作用域。SPEC §22.8 的契约按最终实现写。
- **字符串/字节保持一次性消耗。** 设计稿曾把字符串暂存并入调用末清扫，实测
  bigstring 搅动负载 RSS 5 倍增长（6.2GB 对 1.2GB）：延迟释放撕裂分配器与 GC slab。
  字符串/字节恢复「转换即释放」的旧语义；对象/迭代器/函数保持借用。
- **上游合入。** T4a 基于重放后的 master（上游审计轮 + T 系列重放，`4af8dafb9`）；
  上游 5 个 RED 守卫（issue_521/528/536/541/542）与 gc 类目 2 个 RED 守卫
  （issue_529/530）按上游口径保持红，非本工单缺陷。

#### T4a 验证期间发现并修复的两个泄漏类

1. **回收地址的 freed-guard 压制（bigstring_container_churn 6.2GB 峰值）。**
   `ReleaseLangSlotHandout` 释放字符串缓冲时把地址插入 `s_freedLangResources`；
   分配器把刚释放的 80KB 块立即复用给下一次暂存拷贝，而
   `ConvertVmSlotToLangSlot` 的字符串/字节臂没有为新缓冲清 guard——调用末清扫
   读到陈旧 guard 跳过释放，每个回收地址漏一份暂存拷贝（malloc_history 实证
   5400×80KB 泄漏在 `ConvertVmSlotToLangSlot`）。修复：所有「分配后登记」的站点
   （字符串/字节转换臂、`ApiNewContainer`、`ApiIter`）为新建资源清 guard
   （`ApiMakeString`/`ApiMakeBytes`/`CloneLangSlotArg`/`ApiNewFunction` 原有此纪律）。
   修复后与 master 同环境同负载峰值持平（1188MB 对 1187MB）。
2. **`ApiNewFunction` 包装器泄漏（fs_finalize 376MB 对 36MB）。** 文件对象每
   open 经 `api->NewFunction` 创建约 14 个方法闭包包装器（`LangFuncRef`，malloc），
   `Set` 把函数值存进 VM 对象时 VM 只存裸 native-func ext（不持有包装器），而
   `ApiNewFunction` 从未登记作用域——200k 次 open 漏 280 万个包装器。
   修复：`ApiNewFunction` 把新建的函数值槽登记为调用作用域 handout（跨调用保留
   需 `Retain`，与借用模型一致）。修复后同环境持平（36MB 对 37MB）。

验证：mem_suite 30/30（bigstring 斜率 -0.05kB/sample、fs_finalize 0.02kB/sample），
native_module 27/27×4 轮（含新增 `test_api_probe_scope_retain`：作用域批释放/嵌套、
跨调用保留字符串载荷、`Call` 同槽字符串深拷贝、`Spawn` 完成回调经 CoroUnblock 恢复），
gc/json/http/fs/array/re/os 聚焦套件仅上游 RED 守卫红。`Spawn` 完成回调的投递纪律
（不得从完成线程直接 `Call`——外来线程 quorum 等待与停泊主协程互等；用
`CoroUnblock` 恢复停泊调用方）已入 SPEC §22.8 与探针。

## 修复记录（macOS arm64，2026-12-21，原生数据段）

实施顺序第 8 项：原生数据 `Wrap` / `Unwrap` / `RemoveWrap`，模块不再用属性存放原生指针。

1. **接口**（`lang/api/lang_module.h`）：`LangVmApi` 末尾追加三个入口（9 → 12）；新增 `LangWrapOpts`
   （`structSize` 前缀，`data` / `tag` / `hint` / 保留 `flags` / `finalize`）与 `LangWrapInfo`（`data` / `hint`）。
   绑定以「对象加类型标记」为键，一个对象可按不同标记绑定多份数据；核心表未动，接口版本号保持 1。
   头文件新增内联辅助 `LangTableReady`（领域表 `structSize` 就绪检查）。
2. **VM**（`module_api.cc` / `gc_destroy.cc` / `gc_collector.h` / `gc_types.h` / `gc_registry.cc`）：绑定表以
   （对象头，标记）为键（进程级 + 互斥）；`GcHeader::sweepGrace` 第 14 位 `kNativeWrapFlag` 作快速跳过位，
   `FreeObject` 随其他存活标记一并清除。终结回调统一在 `CallFinalizer` 派发——引用计数归零路径
   （`FinalizeOrDefer` 内联与延迟）、清扫路径（`DeferSweepFinalize`）与进程退出（`ReleaseAll`）全部到达；
   每次派发即摘除绑定，跨路径恰好一次。模块属性锁持有期间不内联运行，与原生 `__finalize` 同规则延迟到
   终结队列排空。派发以 `CloneApiForThread` 取本线程克隆、`GcGuard` 防重入清扫、异常吞并记 `[FATAL]`
   （与 `RunNativeFinalizer` 同纪律）。
3. **迁移**：socket（连接/UDP 句柄的 `__ctx__` + `__finalize` 改为带终结回调的绑定；tcpListen 听监容器改为
   无终结回调的绑定；close 路径 `RemoveWrap` 取回指针自行释放；`__closed__` 标记保留）、array（`__ctx` 改绑定，
   `finalize` 传空保持现行生命周期语义——NdArray 无共享；收集后疑似无释放，另案核实）、pty
   （`__writeCtx`/`__readCtx` 改停泊期间绑定、完成时摘除，写与读各一个标记）、os/pty Windows 适配
   （HANDLE 属性改按名字哈希标记的绑定，重设即替换）、fs（删除一段未使用的指针槽构造死代码）。
   socket/array/pty/os 四个模块初始化补 `LangTableReady(api->Vm(api), sizeof(LangVmApi))` 检查。
4. **守卫**：`tests/native_module/test_api_probe_native_wrap.al`（往返、重复绑定拒、异标记拒、多标记共存、
   `RemoveWrap` 不触发 finalize、收集时恰好一次、`flags`/`structSize` 校验、字典形态容器绑定）+
   `api_probe_mod` 新增 11 个探针；`structSizesMatch` 自动覆盖新表长度。
5. **SPEC**：§22 中英文新增「原生数据」段与领域表行，`LangVmApi` 条目数 9 → 12；§17.1.2 补 Wrap 终结形态。
6. **验证**：`bash tests/run.sh --only socket,array,pty,os,http,native_module --spec --fresh` 四轮
   203 用例，唯一红为 #536 既档 expected-red 守卫（test_array_transpose_snapshot_chain.al，快照/视图语义
   待裁定），其余全绿；wrap 守卫与接口契约探针直跑 PASS。迁移前按代码阅读怀疑字典形态容器上的
   `__finalize` 不被派发（回收器只查对象属性表）；迁移后终结以对象为键，该疑点对 socket 句柄不再适用。

## 修复记录（macOS arm64，2026-12-21，协程表段）

实施顺序第 9 项：协程表定稿——`Park` / `Wake` / `CancelWake` 替换旧的
`CoroBlockWithCleanup` / `CoroBlockWithAbandon` / `CoroUnblock` /
`CoroUnblockByContext` / `CancelStagedNativeWake`，入口数 8 → 6。

1. **接口**（`lang/api/lang_module.h`）：`Park` 用带 `structSize` 前缀的 `LangParkOpts`
   （`ioContext`、`cleanup`、`abandon`、保留 `flags`），`LangStatus` + `resumed` 输出参数报告
   `LANG_PARKED` / `LANG_RESUMED`；嵌套原生调用里的停泊不再抛 C++ 异常，改为挂起可捕获
   `RuntimeError` 并返回 `LANG_EXCEPTION_PENDING`（第 6 阶段的错误通道纪律）。`Wake` 用
   `LangWakeOpts`：`frame` 非空唤醒指定协程、为空按 `ioContext` 唤醒全部（合并两个旧唤醒入口），
   结果经 `delivered` 给出；`CancelWake` 对应旧撤销入口，改返回状态码。两个释放回调
   （`cleanup` / `abandon`）签名统一为 `api` + `LangParkInfo`（带 `structSize` 前缀，
   携带 `ctx` 与释放原因 `LANG_PARK_RELEASE_CANCEL` / `_SHUTDOWN`）。
2. **VM**（`module_api.cc` / `coro_types.h` / `vm.cc` / `park.cc` / `core/io/stdio.cc`）：
   `CoroNativeContextEntry` 增加 `ownerApi`（停泊时捕获的 api，克隆永不释放故关闭时仍有效），
   两个 VM 内部回调调用点改为构造 `LangParkInfo` 传递；协作式 stdout 停泊的内部 lambda 适配新签名。
   `ApiPark` 合并两个旧停泊入口（`abandon` 可空即旧的 cleanup-only 形态），嵌套拒绝走挂起错误槽；
   `ApiWake` 按帧指针有无分流到 `VM::CoroUnblock` / `WakeCorosParkedOn`；`ApiCancelWake` 保持
   `VM::CancelStagedNativeWake` 语义并加空参校验。
3. **迁移**（七个模块 + 两个测试模块 + resume_free 存根，停泊 37、唤醒 47、撤销 2、
   回调签名约 15 个）：fs / os / signal / socket / time / http / pty（POSIX 与 Windows 适配）全部
   改走新入口；每个文件加了本地的 Park/Wake 薄封装，调用点机械替换。三处为旧 throw 通道包的
   `try/catch`（socket recv、fs.waitChange、api_probe yield_probe/spawnWait）改为按返回值释放；
   http serve 的拒绝分支改为显式调用 `HttpServerServeCtxAbandon`（旧 catch 里的释放纪律）。
   socket 的两个停泊回调直接使用回调参数里的 `api`（与 `ownerApi` 同源）。
4. **表检查**：使用协程表的模块（fs/http/signal/socket/time/pty/os）初始化补
   `LangTableReady(api->Coro(api), sizeof(LangCoroApi))`；`structSizesMatch` 契约探针自动覆盖新表长度；
   resume_free 单元测试存根表随新入口数更新。
5. **SPEC**：§22 领域表（6 个入口）、§21.8 的 I/O 阻塞与嵌套禁止两条、§21.9 线程安全、
   §22.8 完成回调投递纪律、§22.9 协程示例、§16.8/16.9/16.14/16.16 socket/time/os/signal 各处
   旧入口名，中英文同步全部改写；核心示例代码块改为 `LangParkOpts` / `LangWakeOpts` 形态。
6. **守卫**：`tests/native_module/test_api_probe_park_contract.al`（flags/空 ioContext 校验、
   frame-free Wake 接受无人停泊的上下文、嵌套停泊 `LANG_EXCEPTION_PENDING` 且异常可捕获、
   park/resume 往返仍 777）；`yield_probe` 既有往返守卫保持。
7. **验证**：`bash tests/run.sh --only native_module,http,socket,fs,pty,os,time,signal,coroutine
   --spec --fresh` 四轮 451 用例，唯一红为 #525 既档 expected-red 守卫
   （test_co_channel_orphan_plain_recv_cancel.al，与本段无关），其余全绿；park 契约、wrap 契约
   与接口契约三探针直跑 PASS。

## 修复记录（macOS arm64，2026-12-24，接口定版段）

实施顺序之外的收尾：把接口定为后续不再变动的形态。版本号保持 1，VM 与全部模块由同一份头文件构建，不承诺
二进制兼容。

1. **头文件基础**（`lang/api/lang_module.h`）：头文件改为合法的 C11（加入 `<stdbool.h>`，内联函数里的
   `nullptr` 改为 `NULL`，补上 `struct LangModuleApi` 的文件作用域前置声明）。导出宏 `AL_API` 改名为
   `LANG_EXPORT`。Windows 下 7 个 libc 改名宏移到 `modules/common/posix_compat.h`。删除没有调用点的
   `MakePtr` 与 `LANG_SLOT_PTR`，删除无人使用的 `LangFuncRef` 声明，联合体成员 `objVal` 并入 `ptrVal`。
   新增入口宏 `LANG_MODULE_ENTRY(Init)`：生成的 `LangModuleInit` 先用 `LangModuleAbiReady` 核对版本、
   六张表指针与各表长度，不一致时返回 `LANG_MODULE_ABI_MISMATCH`。
2. **表结构**：领域表由取表函数改为核心结构末尾的指针成员（`coro`、`loop`、`debug`、`vm`、`object`、
   `policy`）。核心表保留 31 个每个模块都用的入口。新表 `LangObjectApi`（`Wrap`、`Unwrap`、`RemoveWrap`
   与类绑定两个入口）与 `LangPolicyApi`（能力门、配额、受管进程表、验证运行时共 18 个入口）从原
   `LangVmApi` 分出。事件循环的类型擦除入口 `Open` 拆成 `OpenTimer`、`WatchFd`、`OpenActivity`，事件标志
   改为 `LANG_LOOP_READ` / `LANG_LOOP_WRITE`，VM 在模块标志与事件循环自身的标志之间转换。`Receiver`、
   `Module` 改为返回对象槽，`ContainerKind` 改为接收槽。
3. **错误通道与注册**：`RegisterFunctions` 返回 `LangStatus`，整张表先校验后注册，被拒绝的行经输出参数
   给出下标，不注册任何函数。`EnforceCapability` 返回状态码，拒绝时挂起带属性的 CapabilityError。
   `Call` 改为状态码加输出参数。`LangFunctionReg` 增加首个字段 `structSize`，行以 `LANG_FUNC` 书写，
   `NewFunction` 改为接收一行。选项结构体的校验规则写入头文件：接收方接受覆盖引入时布局的长度。
   `Deref` 改名为 `ReleaseToBorrow`。此后没有入口让 C++ 异常跨过模块边界。
4. **新入口**：`Import`（取代 `GetExport`，交出任意模块的命名空间）、`CallEx`（选项 `LangCallOpts`：
   原生被调用方的接收者与关键字参数）、`OnShutdown`（VM 关闭时按后登记先执行运行回调，可取消）。
5. **原生类**：`LANG_SLOT_CLASS` 把类值交给模块，`BindMethod` 与 `BindConstructor` 把原生函数绑定到
   ALang 声明的类上。VM 侧新增按类索引的方法绑定表与构造函数表，`InstCallMethod` 与
   `InstCallMethodKw` 在实例属性和类的 ALang 方法表都未命中时查询绑定，`InstNewObject` 在实例与属性
   就绪后沿继承链运行构造函数。旧的插件接口（`lang/api/lang_native_class.h`、`native_class_plugin.cc`、
   `AL_NATIVE_CLASS_PATH` 扫描及其测试）删除。
6. **迁移**：18 个内置模块及 Windows 适配文件、`modules/common` 的两个共享头、`tests/native_module` 的
   两个 C++ 模块、`tests/ut/resume_free` 的桩、`lang/lsp/gen_stubs.cc` 的录制桩；`tests/ut/http_serve`
   的编译参数补上 `modules/common`。录制桩补上 `sys` 模块注册时读取的两个脚本环境入口，修复了
   `--gen-stubs` 录制 `sys` 模块时的子进程崩溃。
7. **守卫**（`tests/native_module/`）：`test_api_probe_entry_guard.al`（入口核对）、
   `test_native_module_c11_module.al`（C11 编写的模块 `c_probe_mod.c`）、`test_api_probe_import.al`、
   `test_api_probe_call_ex.al`、`test_api_probe_shutdown_callback.al`、`test_api_probe_class_binding.al`
   （原生方法、关键字实参、继承、覆盖、构造函数与构造失败）；`test_native_module_iter_contract.al`
   改为断言注册被拒绝时的状态码、行下标与整表不注册。
8. **SPEC**：中英文第 22 章重写（接口结构、入口契约、扩展规则、原生类绑定一节），7.11 改写为内置原生类与
   绑定原生代码的普通类两种形态；`AGENTS.md` 与 `docs/agents/architecture.md` 的接口规则同步。
9. **验证**：
   - 全部类目加套件七轮（定版段最后一次重建之前）：主轮 1770 项中 1767 项通过，3 项失败是录制桩、
     `resume_free` 桩与 `http_serve` 编译参数三处遗留，本段内已修复；其余六轮除录制桩对应的
     SPEC 用例外全部通过。
   - 修复后的聚焦验证：`native_module`、`native`、`lsp`、`http` 四类目 158/158，SPEC 473/473，
     C++ 单测全部构建并通过，GC 内存套件 30/30，缓存一致性套件通过。
   - 最终重建后的全部类目单轮 1729 项中 1728 项通过，另有两轮 GC 模式轮各 91/91。唯一失败是
     `coroutine/test_co_quota_more_shapes.al` 的一次偶发：第 4 段派生休眠协程时配额尚未归还而抛出
     BudgetExceededError，同一二进制重跑 8 次与此前 6 次运行均通过，与本段改动无代码路径关联，
     根因尚未测定。
   - ASan 构建：`native_module`、`class`、`coroutine`、`gc` 类目 495/495 通过；随后 4 个 GC 压力用例
     出现 `MarkPush` 读毒化对象，与 `reviews/issues/issue_552_asan_mode_gc_root_poison_family_20261223.md`
     记录的用例和签名一致，该单立案时已在改动前的基线上复现。

## 平台复验记录（Linux 与 Windows 构建机，2026-12-24）

复验树 `eeb5489b4`（定版段之后的三处平台修复：`native_obj` CMake 显式源列表、Windows 派生
路径 8 处 `LangReceiverPtr(api)`、`build.ps1` 锁定部署二进制的轮换）。两个跟随提交（shutdown
守卫 CRLF 读回修正 `7d29ebf40`、time.strftime 多字节格式修复 `c7d9555cb`）也在两平台同树复验。

- Linux 构建机（GCC 12.3，8 核）：全量增量构建 RC=0。聚焦套件（28 类目 + 套件）主轮
  1130/1131，唯一失败是 SPEC 套件里的 `test_http_timeout.al`：其 `delay_server.al`（端口
  19199）受并发的下游验证构建扰动，服务器就绪后单测直跑 PASS，`tests/SPEC/run.sh` 复跑
  473/473。GC 周期轮 94/94、取证轮 94/94、缓存 flat-name 10/10、字节码 dump 12/12、内存
  套件完成（473s）。
- Windows 构建机（MSVC 2022）：全量构建 RC=0。首轮套件被旧部署二进制污染（部署时目标被
  挂起进程锁定而静默留旧，旧 VM + 新 DLL 混跑，污染轮内 191 项判负）——`build.ps1` 轮换
  修复后恢复运行（非 -Fresh）1128 项 1125 通过，余 3 项：`ut/embedder_policy` 与
  `ut/verification_clock`（POSIX-only 单元测试，基线记录仅覆盖 macOS/Linux），以及
  `test_api_probe_shutdown_callback.al`（新守卫自身按 `\n` 切分未容忍 CRLF，
  `7d29ebf40` 修复后单测四轮 PASS）。SPEC 473/473。
- 下游 AUI 迁移（`3de3654a`，7 模块迁到定版接口）：macOS 套件 244/244；Linux 构建与套件
  240/244（4 项失败均与迁移无关，见会话汇报）；Windows 构建与套件 236/244，其中
  UT-I18N-004 的失败即 `tofix_issue_562` 的 strftime 多字节缺陷，修复后复跑 38/38，其余
  7 项为 ConPTY 时序、套件时间预算与平台能力差异（ut_package 断言 macOS 包结构、
  ut_platform 断言 Linux 托盘后端等），无一项归属接口迁移。

## 审计方验收记录（2026-12-30）

原生模块接口重构：`tests/native_module/` 的契约守卫（`test_api_probe_native_wrap.al`、`test_api_probe_park_contract.al`、`test_api_probe_container_observe.al`、`test_api_probe_shutdown_callback.al`）在 macOS 上四种调度模式通过；Linux 构建主机在当前 HEAD 上 native_module 类目与 UT 通过；Windows 构建主机上全部模块按新头文件编译通过。接口头的核心表与领域表结构、SPEC §22 中英文一致。遗留的文档残留（SPEC_zh §22.8 标题与一处 Deref 行、修复单的核心表计数与两个失效提交号）记入审计报告，由开发方在后续文档提交中清理。
