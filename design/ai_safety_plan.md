# AI 执行管控安全计划（能力门控与资源配额）

日期：2026-11-18。状态：方向已经定案。本文档是特性清单与方案骨架，实施时逐项展开为详细设计并做提交切分。

目标：为“AI agent 执行 ALang 脚本”的场景提供语言运行时级的执行治理：能力默认拒绝、资源可以设配额、退出通道不被脚本抵消，同时普通运行不受影响。姊妹文档：`design/ai_affinity_plan.md`（正典化与反馈回路，与本计划相互引用）。

---

## 0. 定案决策

| 决策 | 内容 |
|---|---|
| D1 默认拒绝规则：分层默认 | 普通运行保持全信任（Node 的 seat belt 定位）；场景配方一次性表达硬管控（SPEC §20.11：agent 配方 = 门控默认拒绝 + 资源配额 + 信号保护 + 超时）。agent 场景用一条命令进入受限执行。不采用 Deno 式全局默认拒绝 |
| D2 门控粒度：Deno 式可限定范围授权 | `--allow-*` 按目录/host/变量名限粒度，`--deny-*` 覆盖 `--allow-*`，`-A` 是逃生开关；权限不是简单开关，而是范围规则 |
| D3 配额语义：软硬双轨 | 软超限抛出可捕获异常，agent 可以捕获后降级继续运行；硬超限走看门狗终态（dump + 强制终止）。硬语义由 `--timeout-hard` 显式给出，单项选项可配置软语义 |
| D4 语言层只负责语义级门控与 VM 原生配额 | OS 沙箱（Landlock/Seatbelt/AppContainer）只编排不实现；原生模块行为、子进程内部、凭证隔离明确划出范围（§8） |

## 1. 威胁模型与分层职责

### 1.1 三类失控场景

1. 能力滥用：AI 生成的代码拿到了不该有的副作用能力——`fs.removeTree`、外联数据外带、`os.system` 拉起任意进程、`os.setEnv` 改写环境、`os.kill` 进程组广播（`modules/os/os_adapter.cc:970`）
2. 资源失控：AI 写出死循环、递归生成或输出洪泛。当前没有 CPU 总预算，没有堆上限，没有 stdout 配额，最先受影响的是 agent 宿主的上下文与磁盘
3. 治理失效：脚本主动抵消宿主的终止手段。`catch e : SystemExit` 可以拦截 `exit()`（SPEC §8.3.5.2 允许）；`registerExitHandler` 无超时，可以挂死退出路径；`signal.enableSignals(["SIGTERM"])` 经 `sigaction` 替换默认终止处置后，SIGTERM 不再能终止进程（`modules/signal/signal_posix.cc:120`）；`setRawMode(true)` 会关闭终端 ISIG

### 1.2 分层管控矩阵（谁管什么）

| 层 | 代表技术 | 职责 | ALang 立场 |
|---|---|---|---|
| 容器/VM 级 | gVisor/Firecracker、Windows Sandbox | 凭证不会被写入磁盘、整机对外网络出口（egress）、多租户隔离 | 不自行实现；保证可以被部署进容器 |
| OS 级沙箱 | Landlock/seccomp、Seatbelt、AppContainer | 原生代码与子进程、fd 继承、symlink 逃逸 | 只编排不实现（P2 §9）：包成可选策略对象，失败时显式降级报错，绝不静默地无沙箱运行 |
| 语言运行时级 | Deno 权限模型、Node Permission Model | 语义级默认拒绝、per-coroutine 配额、CapabilityError 分类、audit、运行时 query/revoke | 本文档的主体内容——这是只有语言运行时层能做的一层 |

业界教训（进 SPEC 的三条硬约束）：symlink 解析必须先于路径校验，即先 canonicalize 再比对 allow 规则；网络 allowlist 本质上是能力授予，白名单域名内的任意 API 都是攻击面，所以代理实现要极简；在信任建立之前解析的配置都是攻击面，所以 ALang 项目级配置必须在权限模型生效之后加载。

## 2. 现状盘点

### 2.1 可复用的基础机制

| 底座 | 位置 | 管控用途 |
|---|---|---|
| SIGURG 异步抢占 + 节拍检查点（每切片 2ms 墙钟预算，`kMaxPreemptRounds` 升级链） | `lang/c/vm/sysmon.h:42,152`、`sysmon.cc:582-635` | 时间预算的判定位置：节拍检查点累计墙钟时间与 deadline 比较，到点执行软/硬超限处理 |
| 看门狗 dump+abort 终态执行器 | `lang/c/vm/sysmon.cc`（DumpAndAbort，调用点 `sysmon.cc:485/506/613`）、`kill -USR2` 无伤转储（`sysmon.cc:300` 附近 InstallDumpRequestSignalHandler） | 硬超限与强杀的终态通道；宿主观察接口现成 |
| 四处深度上限（可捕获 RuntimeError 模式） | 函数递归 `lang/c/vm/vm.h:2006`（AL_RECURSION_LIMIT）、解析 `lang/c/parser/parser.cc:34`（AL_PARSE_DEPTH）、编译器与嵌套等待泵同族（`lang/common/env_limits.h` 严格解析器） | “预算型可捕获异常”的现成模式，配额项仿照实现 |
| coScope 合作式取消 | `lang/c/vm/core/sync/lock.cc:461`（fail-fast 取消传播）、取消注入 `lang/c/vm/core/coro/slice.cc`（解释态逐指令）、SPEC §14.13 | 软超时在语言层的实现方式；盲区见 §4.5 |
| bundle 路径越界防护 | `lang/cli/pack.h:46`（IsSafeModuleRelPath，构建端+加载端双校验）、SFX payload SHA-256（`lang/cli/self_extract.h`） | 不可信路径校验的现成先例；完整性机制已有，信任链缺失（P2） |
| GC 分配预算棘轮 | `lang/c/vm/gc_collector.h:957`（InitThreshold，AL_GC_MAX_THRESHOLD） | 堆顶硬上限的实现位置 |
| 模块注册单点 | 原生模块唯一入口 `LangModuleInit`，API 全经 `lang/api/lang_module.h` 函数表；dlopen 在 `lang/c/vm/core/ops/fused.cc:97` | 能力门的天然拦截位置：在模块 API 注册/调用边界插门，一个门层覆盖全部 15 个原生模块 |
| SIGURG 保护先例 | `modules/signal/signal_module.cc:108-112`（SIGURG waitable=false，enable/wait 拒绝） | 保护信号表（§5）的既有实现模式 |

### 2.2 缺口清单

| 缺口 | 证据 |
|---|---|
| 文件/网络/环境/进程四类门都没有权限门控 | `modules/fs/`、`modules/socket/`、`modules/http/`、`modules/os/` 全部直通系统调用；SPEC 无权限章节 |
| 无 CPU/内存/输出/文件大小/协程数量配额 | 时间片只保证公平轮转；GC 棘轮只防单轮清扫超时，堆可以无限增长；print 无输出配额 |
| eval“沙箱”只是写作用域隔离 | 名字查找沿活跃帧栈向外逃逸（`lang/c/vm/core/ops/call.cc:3876` FindLoadedName 可读到外层 `os`/`fs` 命名空间）；eval 定义的函数合并进主模块符号表（`lang/c/vm/core/eval.cc:715`）；`debug.printExpr` 是第二个动态求值入口 |
| 原生模块加载无门禁 | `fused.cc:97` 直接 dlopen，无禁用/白名单；`AL_NATIVE_CLASS_PATH` 插件扫描获得同等信任（该插件扫描机制其后移除：原生类改由原生模块绑定到 ALang 声明的类上，见 SPEC 的原生类绑定一节） |
| 三条退出逃逸路径全部开放 | `SystemExit` 可捕获（`lang/c/vm/core/intrinsics.cc:3169` 处注释已明示）；exit handler 无超时（`intrinsics.cc:3163` 起，运行于 `vm.cc` 退出路径）；SIGTERM/SIGINT/SIGHUP 可等待、可抵消（`signal_module.cc` 可等待表）；`StartBackend` 还会主动解除信号掩码（`signal_posix.cc:95-107`） |
| 管控参数走环境变量 | `os.setEnv`（`modules/os/os_adapter.cc:172` 起）可在进程内改写环境；延迟到首次读取的参数存在被改写的窗口 |

## 3. 层 1：能力门控

### 3.1 选项语法（D2）

```
al --allow-fs=<dir>... --allow-net=<host>... --allow-env=VAR... \
   --allow-run --allow-signal=<sig>... --allow-native=<mod>... \
   --allow-eval --allow-exit-handler --allow-gc-collect \
   --deny-fs=/etc --deny-net=internal.corp script.al
```

- 默认全部拒绝（在 `--permission` 门控下）；普通运行不受影响（D1）
- `--deny-*` 永远覆盖 `--allow-*`（可以先授予大类，再抠出敏感子集）；`-A/--allow-all` 是逃生开关
- 权限配置可以写入项目文件，但加载时机必须在权限模型生效之后（§1.2 教训三）

### 3.2 场景配方（原 `--agent` 组合包）

不设预设选项：场景由细粒度选项组合而成，典型配方表固定在 SPEC §20.11。agent 沙箱场景的配方为 `--permission --timeout-ms=600000 --timeout-hard`（门控 + 硬预算；spawn/eval/exit-handler 等由门控默认拒绝自然覆盖）。§20.11 覆盖 agent 沙箱、只读执行、受限网络/文件访问、环境变量白名单、资源限流、审计观测、运行时降权等场景族。

### 3.3 拦截位置与门控清单

- 原生模块：在 `LangModuleApi` 注册/调用边界插门层——fs（open/read/write/remove/rename/chmod 族）、os（system/popen/spawn/kill/setEnv/unsetEnv/chDir/chmod）、socket（全部）、http（全部 + server）、pty.spawn、signal（enable/wait）、debug（breakPoint/printExpr）、gc.collect、time.sleep 不设门（无副作用）
- 内建：`eval`/`exec`（§6）、`exit`/`registerExitHandler`（§5）、`setRawMode`/`feedInput`/`readRaw`、`panic` 不设门（属于脚本自杀类操作，由配额管理）
- 判定失败的统一出口：抛 `CapabilityError`（§3.4）；audit 模式（§3.6）只记录
- 门配置是宿主注入的 C++ 层结构（VM 构造时定型），不经过环境变量（§2.2 环境变量改写教训）；`os.setEnv` 对权限配置没有影响；脚本侧运行时只能收窄能力（revoke 与配额/预算调低 API，§3.7）
- CLI 选项分层（粒度由粗到细，无预设选项）：L0 默认拒绝规则（`--permission` 开启门控后，未授予即拒绝；`--no-eval` 附加 solo 门）→ L1 授予（`--allow-*`，fs/net/env 分别按读/写、连/听、读/写方向拆分，旧三选项保持双向语义）→ L2 拒绝（`--deny-*` 清单，外加覆盖全部 13 个能力种类的 `--no-*` 无条件拒绝，优先于 `-A` 与一切授予，非门控运行同样生效）→ L3 预算（`--max-*`/`--timeout-*`）。判定顺序：无条件拒绝与拒绝清单最优先，其次是 `-A`，再次是授予项与默认拒绝规则。完整性约束：每个 CapabilityKind 必须同时具备 `--allow-*` 与 `--no-*` 选项（新增能力种类时同步补齐这两个选项）；toggle 类在门控下统一默认拒绝（exit.handler 与其余 toggle 一致）。原生模块导入默认放行（标准库经 dlopen 装载，`import fs` 必须可用，真正的边界在函数级门）；场景组合配方固定在 SPEC §20.11
- 双平台解析器（argp 与 Win/macOS 手写链）共享同一个选项绑定函数（`ApplyCapabilityFlag`），两个解析表不允许在选项语义上漂移

### 3.4 CapabilityError

- 新异常类：挂在 `Error` 之下、与 `PermissionError` 平级（挂在 `lang/c/vm/exceptions.h:379` ExceptionHierarchy 单表）。有意不复用 OS 语义的 `PermissionError`，agent 可以按类型捕获并降级
- 属性：`.capability`（如 `"fs.write"`）、`.resource`（路径/host/变量名）、`.mode`（`"deny"`/`"audit"`）
- 错误码：与 `ai_affinity_plan.md` §3.5 的分段对齐，分配在 5xxx 模块/导入段之后的新 6xxx 工具/权限段（编码表实施时确定）

### 3.5 路径规则硬约束

- fs 允许/拒绝规则匹配一律先 realpath 解析再比对（symlink 教训）；比较使用规范化后的绝对路径
- `fs.walk/scanDir/copyTree` 递归入口复用同一判定；句柄打开后不重复判定（与 Node 的 revoke 语义一致：不回收已授权时打开的句柄，文档明示）
- 拒绝时错误携带 `.resource`，值为请求的原始路径与解析后路径

### 3.6 audit 模式

- `--permission-audit`：违规只记录不拒绝。输出为结构化事件（`{capability, resource, line}`）打到 stderr，`al run --json` 时进入 `events` 数组
- 用途：agent 行为审计、"先观测后收紧"的推广路径、事后审查日志

### 3.7 运行时 capability API

- 内建 `capability.query(cap, resource?)` / `capability.request(cap, resource?)` / `capability.revoke(cap, resource?)`：语义对齐 Deno/Node——query 只读；request 在 TTY 交互场景询问宿主（非 TTY 直接失败）；revoke 不可逆，且不关闭已打开句柄（Node 教训写进 SPEC）
- revoke 是"启动后降权"的正式途径：脚本在自初始化阶段完成后主动收窄自身能力
- 配额与预算参数同样可以在运行时收窄：`capability.setQuota(kind, ceiling)` / `capability.shortenTimeout(ms)` / `capability.setSliceBudget(ms)`（配套查询函数 `quota` / `sliceBudget`）。只能降低、不能升高，不可逆，立即生效（非门控运行同样生效）；尝试加宽一律抛 `ValueError`，嵌入宿主不受限。并发收窄按单调最小值合并（CAS），M:N worker 并发调用不会把已收窄的上限回退；策略读取使用加锁快照，收窄与检查互不冲突

## 4. 层 2：资源配额（D3 软硬双轨）

| 配额 | 选项 | 软语义 | 硬语义 | 实现位置 |
|---|---|---|---|---|
| 墙钟总预算 | `--timeout-ms N` | 抛出可捕获的 `BudgetExceededError`（属性 `.kind="time"`，agent 可捕获后继续） | 走看门狗 DumpAndAbort 终态，退出码 124 | 节拍检查点累计 deadline（sysmon SIGURG 通道）；原生调用驻留见 §4.5 |
| 堆上限 | `--max-heap M`（字节） | 抛出可捕获的 `AllocationError` | 同选项 `hard` 变体走终态 | 在 `gc_collector.h:957` 的棘轮旁边增加硬上限判定 |
| stdout 输出量 | `--max-output-bytes N` | 抛出可捕获的 `BudgetExceededError`（`.kind="output"`） | 硬模式直接终止写协程 | 在 stdout 协作写路径计数（`lang/c/vm/core/io/stdio.cc`）；这是防 agent 上下文洪泛的关键项 |
| 单文件写入 | `--max-fs-bytes N` | `CapabilityError` 同族可捕获异常 | — | fs 模块 write 路径 |
| 协程数量 | `--max-coroutines N` | 在 spawn 处抛可捕获 RuntimeError | — | 调度器创建计数（worker 线程池已有 1..64 范围限制先例，`core/mn/scheduler.cc`） |
| 输出转义过滤 | `--filter-ansi` | — | — | stdout/pty 写出时剥离 ANSI 转义序列（借鉴 WASI 实践，防 TUI 注入） |

- 配额判定全部挂在节拍检查点与写路径的单点上，常态开销为零（预算关闭时与现有深度上限同价）
- 软超限异常可被 `catch`；硬语义走 `--timeout-hard` 显式选项（D3）

### 4.5 原生调用驻留盲区

- 合作式取消/软超时的盲区：困在 defer-to-completion 长原生调用（如 `os.system("sleep 3600")`）中的协程，cancel 标志只能等调用完成才能交付（`sysmon.cc` 对长原生调用的既有观察）
- 方案：软超时到期时，对驻留在原生调用中的协程发显式诊断（`event: native_call_resident` + 调用名）；硬模式直接走看门狗终态杀进程。不引入强杀协程的原语（M:N 共享堆下不安全，SPEC §14.14 已声明取消是协作式的）
- 文档明示：agent 宿主对“必须限时终止”的场景，用硬模式加 OS 级进程超时两层保护

## 5. 层 3：退出与信号治理

受限模式（`--permission`）下生效，普通运行不变：

1. 保护信号表：`SIGTERM`/`SIGINT`/`SIGQUIT`/`SIGUSR1`/`SIGUSR2` 加入不可等待表（模式复制 `signal_module.cc:108-112` 的 SIGURG 先例）——脚本 `enableSignals/waitSignal` 对表内信号抛 `CapabilityError`；无门控模式仍可等待，保持普通用法不变
2. exit 不可拦截：`exit()`/`sys.exit` 抛出的 `SystemExit` 在受限模式下绕过 `catch`，只有 `finally` 代码块会先运行（复用 panic 的展开语义 SPEC §14.6.1）
3. exit handler 超时：退出路径的 handler 运行加固定超时，超时记 stderr 并强制继续退出链（现状可被 `signal.waitSignal` 自旋挂死，需在 `vm.cc` 退出路径加 deadline）
4. 转储通道保护：`kill -USR2` 外部转储 handler 注册后不可被 `signal.enableSignals` 覆盖（SIGUSR1/2 入保护表后自动满足）
5. `os.kill` 限权：禁止 `-1`/`0` 这类进程组广播目标；禁止杀 VM 自身进程与祖先进程；`--allow-run` 已授予时才可杀自己 spawn 的子进程
6. `setRawMode` 需 `--allow-terminal`：受限模式默认拒绝，因为终端层 ISIG 是宿主 Ctrl-C 治理通道

## 6. 层 4：加载与动态求值的收缩

| 特性 | 语义 |
|---|---|
| `--no-native` | 拒绝 dlopen 任何原生模块（`fused.cc:97` 路径统一拒绝）；stdlib 原生模块一并拒绝，只剩下源码模块（logging）与纯语言 |
| `--stdlib-only` | 把模块搜索限定在标准库目录 + 入口目录白名单（`AL_MODULE_PATH` 不生效），原生模块只允许按显式枚举清单加载 |
| `--allow-native=<mod>` | 显式枚举可加载的原生模块；未列入即 `CapabilityError`（`.capability="native.load"`） |
| `--no-eval` | `eval`/`exec`/`debug.printExpr` 三个动态求值入口统一抛 `CapabilityError`。拦住的是入口，不改 eval 既有作用域语义；eval 能力收缩还涉及名字逃逸收缩与符号合并通道封堵，另行设计，本计划只定开关 |
| `AL_NATIVE_CLASS_PATH` 插件扫描 | 该机制其后整体移除：启动期不再扫描原生类插件，原生类改由原生模块绑定到 ALang 声明的类上 |

## 7. 层 5：Agent 工具链配套

1. `al run --json` 的 `events` 字段：事件词汇表统一定义——`capability_denied`、`capability_audit`、`budget_exceeded`、`native_call_resident`、`signal_protected`、`exit_forced`；每事件带 `capability/resource/line` 字段。诊断形状与错误码归 `ai_affinity_plan.md` §3.1/§3.5
2. 静态能力预扫描：`al --capability-scan script.al`——解析 import 图与模块函数调用点，输出该脚本"需要的能力清单"（fs 写、net host、spawn、eval...），供 agent 宿主在运行前生成 `--allow-*` 参数或交人审。扫描器放在 `lang/lsp/`（与诊断共享前端），清单格式与 §3.1 选项一一对应
3. permission broker（权限代理进程）接口：`AL_PERMISSION_BROKER`（受限模式下生效）——所有门判定经 unix domain socket 询问外部策略进程，broker 失联即拒绝并终止进程（Deno broker 模式：判定外置、失败封闭）。首版只在门层留接口，代理实现是宿主侧职责
4. 嵌入宿主能力子集：`LangModuleApi`/`c_api.h` 增加配额与门配置注入 API（`SetCapabilityPolicy`/`SetBudgets`），apy（`py/`）进程内嵌入默认继承宿主全权、可显式收窄——嵌入路径与 CLI 路径共用同一门层实现

## 8. 职责边界与逃逸途径声明（进 SPEC）

参照 Deno 的边界声明做法，SPEC 新章节必须明示：

- `--allow-run` ≈ `--allow-all`：子进程以自身全权运行，语言层无法约束其内部行为
- `--allow-native` 列出的模块直接发起系统调用，语言层门控对其内部行为无效
- `os.spawn` 出的子进程继承 OS 权限，不继承 ALang 能力规则；进程级边界归 OS 沙箱编排负责（§9）
- 凭证不会被写入磁盘、整机对外网络出口、多租户隔离是容器/部署层职责
- 门控/配额是治理层（约束 AI 写错、限制 agent 影响范围），不是安全边界。对抗恶意攻击者需要 OS/容器层配合——在 Node "seat belt" 定位与 Deno "security boundary" 定位之间的现实立场：场景配方（§20.11）的目标是防失控，不宣称防恶意

## 9. 阶段划分

| 优先级 | 内容 | 提交切分 |
|---|---|---|
| P0 | 门层骨架（VM 构造时注入的不可变策略结构）+ `CapabilityError` + fs/net/env/run 四门 + 场景配方（§20.11）+ `--no-eval`/`--no-native` + 信号保护表 + audit 模式 + `--timeout-ms` 硬/软双语义 | 门层与异常类先行（含 SPEC 章节骨架）；四门逐模块小步提交，每步带 `tests/safety/` 守卫用例；信号治理独立提交 |
| P1 | `--max-heap`/`--max-output-bytes`/`--max-fs-bytes`/`--max-coroutines` + `capability.query/request/revoke` + 静态能力预扫描 + `al run --json` 的 events 合并 + exit handler 超时 | 配额逐项提交（软硬语义各带固定行为的回归测试）；预扫描与 JSON 输出独立提交 |
| P2 | permission broker 接口 + OS 沙箱编排（`--sandbox-os` 策略对象）+ bundle 签名信任链 + 嵌入宿主 API 的收窄 + `--filter-ansi` | 逐项独立设计文档 |

## 10. 验收与测试策略

- 新增 `tests/safety/` 类目：每条门控/配额/信号保护一个独立用例，`assert()` 验证拒绝语义与 `.capability/.resource` 属性；audit 模式用例断言事件输出不拦截
- `tests/error/` 补 `CapabilityError`/`BudgetExceededError` 的固定格式回归测试（含错误码前缀）
- 门层的零常态开销用基准测试守护：`benchmark/run.sh --al-only` 改动前后对照（无权限运行路径不得变慢），结果记 `docs/agents/baselines.md`
- SPEC 同步：异常层次表（§8.3）、新增“执行管控”章节、各模块 API 的异常表补 `CapabilityError` 行；`tests/SPEC/` 同批附带固定行为的回归测试

## 11. 开放问题

1. fs 允许规则是否需要 glob（`--allow-fs=./data/**`）——首版建议仅目录前缀，glob 视宿主需求再议
2. `capability.request` 的 TTY 交互协议（复刻 Deno prompt 还是仅宿主 API）——依赖 permission broker（权限代理进程）的实际部署形态
3. eval 能力收缩的完整方案（名字逃逸与符号合并通道）——独立设计文档，避免本计划范围膨胀
4. 配额事件的频率上限（audit 日志自身也可能输出洪泛）——实施期定采样策略
