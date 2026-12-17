# tofix_issue_495 — 原生模块 C 接口重构为稳定的核心表与领域表

- **状态**: tofix（2026-12-17 开发方实施，按阶段提交，待审计方验收）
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
