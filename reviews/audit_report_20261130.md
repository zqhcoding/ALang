# 全库审计报告（2026-11-30）：语言/内置/模块全面缺陷挖掘

## 元信息

- **审计对象**：ALang 全部语言层（lexer/parser/compiler/VM/GC/JIT/协程调度）、全部内置函数与内置类型方法、全部原生模块（fs/os/socket/http/pty/signal/sys/time/debug/json/re/math/codec/path/array）、治理层（capability 门控/静态扫描/CLI/打包）与字节码缓存、模块导入。
- **审计基线**：`906c3bc4`。文中行号以该基线为准，后续提交会使行号漂移，以「文件路径 + 代码引用」为准定位。
- **方法**：按 20 个领域并行子代理逐行读码 → 对最高危结论逐条直读复核（本报告标注「已读码确证」）→ 发现统一归并为问题单 #344–#417（74 单，覆盖约 230 项发现）。静态读码结论在修复阶段逐条探针复现；无法复现的转 resolved 并在单内附证据。
- **裁决（所有者已确认）**：
  1. 模块 ABI 保持 `LANG_MODULE_API_VERSION 1`（atui 弃用，aui 为现役下游，字节同步即布局契约）；
  2. 全部发现先开票后修复，按 P0–P6 阶段推进；
  3. Windows-only 缺陷开票并修复（平台条件编译，本机保证编译通过，票内注明待远端 Windows 实机验证）；
  4. SPEC 与实现不一致处以 SPEC 为准修实现；确属实现更合理的逐条列出改 SPEC。
- **验证策略**：修复阶段只跑相关用例（`--only <触及类别>` + 新守卫单跑）；全部完成后 macOS/Linux/Windows 三平台各跑一次全量，全 PASS，失败即修。

## 审计期间上游已解决项（不另立单）

| 审计发现 | 解决提交 |
|---|---|
| fs.stat 的 mtime/ctime/atime 截断到整秒（上游单 #343） | `906c3bc4`（平台时间戳小数秒 + 守卫 `tests/fs/test_fs_stat_mtime_fractional.al`） |

## 统计

| 批次 | 票号 | 票数 | 主题 |
|---|---|---|---|
| P0 本任务提交引入 | #344–#351 | 8 | 提交审计缺陷 F1–F8 + 守卫强化 G1–G11 |
| P1 破坏性/数据丢失 | #352–#356 | 5 | fs/os NUL、kill 截断、输出截断、假成功、原生引用泄漏 |
| P1 越界/内存破坏 | #357–#366 | 10 | array 越界、切片溢出、容器回调 UAF、GC finalizer、module_api 所有权 |
| P1 JIT/融合指令 | #367–#376 | 10 | JIT 错误结果与守卫缺失、类型特化运算、比较语义、finally 处理器 |
| P1 词法/解析/导入/缓存 | #377–#384 | 8 | 解析崩溃、后缀胶水、静默接受、导入竞态、缓存失效面 |
| P1 TLS/网络/治理 | #385–#389 | 5 | TLS 主机名、门控绕过、二进制体截断、socket 挂死/UAF、治理一致性 |
| P3 并发运行时 | #390–#398 | 9 | 信号 UAF、channel FIFO、事件循环注册、协程配额、数据竞争、spawn fd |
| P4 治理 CLI | #399–#401 | 3 | 扫描器缺口、打包安全、CLI 选项 |
| P2 语言正确性 | #402–#411 | 10 | 全局函数溢出、容器语义、json/re/math/codec/str/path/array 语义 |
| P5 SPEC 对齐 + 文档卫生 | #412–#417 | 6 | 各模块 SPEC 对齐家族、文档漂移、测试错位 |
| **合计** | **#344–#417** | **74** | 约 230 项发现 |

---

## P0：本任务提交引入的缺陷（#344–#351，开发批自审 + 审计方复核）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 344 | 高 | 4 个新增 fs 守卫的 Windows 分支调用不存在的 `os.getenv`，且 `BASE` 直接取 `%TEMP%` 后 `fs.removeTree(BASE)`——名字改对后会在 Windows 上清空用户临时目录 | `tests/fs/test_fs_{copy_file_edges,rename_edges,write_family_edges,open_mode_matrix}.al` |
| 345 | 高 | copyTree 配额预检与拷贝共享 `visited` 集合：配额开启时对无环链接误报 ELOOP（先建目标目录再抛）；follow 模式 visited 不出栈，两个链接指向同一目录被当环拒绝；`CopyTreeState::bytes` 死字段；walk 错误 `.path` 归因到源路径 | `modules/fs/fs_adapter.cc` copyTree |
| 346 | 高 | 链接根守卫按原始拼写探测：`~/link`、`link/`、`link/.` 绕过守卫作用到链接目标（removeFile/removeTree/removeDir/copyTree 四处同一形状） | `fs_adapter.cc` `PlatformIsSymlink` 调用点 |
| 347 | 中 | 门控路径规则展开 `~` 后，`os.chDir`/`os.chmod` 门控判 `$HOME/...` 而实现仍用字面 `~` 路径执行：判定与执行不一致 | `lang/c/vm/capability.cc` 与 `modules/os/os_adapter.cc` |
| 348 | 低 | 信号在 audit 模式一调用产生两条事件行（边界判 `enableSignals`/`waitSignal` 一条，模块内按信号名再判一条） | `capability.cc` + `signal_module.cc` |
| 349 | 高 | copyFile 同文件判定仅比较路径字符串：硬链接/绑定挂载仍截断共享 inode 且假成功；同路径检查先于源分类，缺源时错误类型变 EINVAL | `fs_adapter.cc` `FsCopy` |
| 350 | 中 | ABI 删除/重排成员但版本保持 1，与 SPEC「删成员/重排须 bump」条款矛盾（裁决保持 1：改头注释与 SPEC 表述为「字节一致 vendored 头即布局契约」） | `lang/api/lang_module.h` + SPEC §22 |
| 351 | 中 | 守卫强度强化 11 项（G1–G11）：staticFile NUL 用例非 NUL 也 404（恒绿）、fs 门控矩阵 both-paths 用例未真覆盖双路径、信号 audit 只查存在不查条数、copyFile 守卫缺 errno/消息/硬链接断言、copyTree 守卫接受任意 OSError 且不查目标未建、udp 守卫不查 `.resource` 且容忍 SYS-ERR、配额守卫容忍空目标已建且 truncate 无落盘断言、removeDir 悬空链只断言 threw、net 矩阵对确定性操作接受 SYS-ERR、udp edges 第 4 段无断言、tilde/scan 守卫缺 os.chDir/chmod 侧 | `tests/` 各对应守卫 |

## P1：破坏性/数据丢失（#352–#356）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 352 | 致命 | 路径参数含 NUL 静默截断：`std::string(path)`/`strlen` 在首个 NUL 处截断，删除/写入/改名作用于前缀路径（`writeFile("keep.txt\0.bak")` 覆盖 `keep.txt`；`removeTree("build\0-old")` 删 `build`）。fs 全接口同型 | `fs_adapter.cc` `ResolvePath` 及各原始拼写探测点 |
| 353 | 致命 | `os.kill` 的 pid 以 int64 校验后 `static_cast<pid_t>` 截断传内核：`kill(2^32)` 变 `kill(0)` 杀自身进程组、`kill(2^32-1)` 变 `kill(-1)` 广播同用户全部进程；pid 0 未拒绝；signal 同样截断；门控仅查 spawn 开关（kill(0)/kill(-1) 均放行） | `os_adapter.cc` `OsKill`（已读码确证） |
| 354 | 高 | 输出/参数 NUL 截断家族：`popen`/`popenBytes` 输出首 NUL 后丢弃；spawn `read()/readBytes()` 与 pty `read()` 同型；`system` 命令、spawn argv 元素、setEnv 名/值 NUL 截断 | `os_adapter.cc`、`pty_adapter.cc` |
| 355 | 高 | copyFile 忽略 `fclose(dst)` 失败：缓冲写在工作于 close 时才落盘，失败仍报成功（目标空/短）；copyTree 以文件为源时先建目标目录再失败（残留目录） | `fs_adapter.cc` 拷贝与 copyTree |
| 356 | 高 | 原生持有引用泄漏/UAF 家族：fs.walk 每个产出元组 `RetainObject(item)` 永不释放（逐目录泄漏）；re.findIter 两个迭代器共享一次 retain（先销毁者释放后另一迭代器悬垂）；debug.locals 每次调用泄漏 frameInfo 字典；ApiListIter/ApiDictIter 正常路径 `GcUnref` 但漏 `NativeHeldRefsRemove`（注册表持续标记）；回调内抛出泄漏当前元素 pin | `fs_adapter.cc` walk、`re_adapter.cc` findIter、`debug_adapter.cc` locals、`module_api.cc` 迭代器 |

## P1：越界/内存破坏（#357–#366）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 357 | 致命 | array 维度乘积溢出：`eye(2^32)` 使 `n*n` 回绕为 0，空 vector 上立即越界写崩溃；zeros/ones/full/zerosLike/onesLike 同型（shape 与存储失配，后续 at/trace/T/row 越界） | `array_adapter.cc` 构造族 |
| 358 | 高 | arange 无元素数上限；`(size_t)ceil(双精度)` 越界转换 UB；不查 heap 配额（`arange(0, 2e9)` 预留 16GB）；构造与 `apply` 回调抛出路径泄漏整个数组与函数引用 | `array_adapter.cc` arange/apply |
| 359 | 致命 | list.slice 与下标切片步长溢出：`i += step` 回绕负值后 `elements[负]` 越界读崩溃（`a.slice(5, 6, INT64_MAX)`） | `list_methods.cc` slice、`attr.cc` LoadSlice |
| 360 | 高 | 容器遍历期间回调修改容器 → UAF/死循环：list/dict 的 map/filter/reduce 回调内 append/put/clear 使迭代引用悬垂；for-in 中插入使循环永不终止；dict.reduce 跟随回调新增条目 | `list_methods.cc`、`dict_methods.cc`、`attr.cc` for-in |
| 361 | 高 | native `__finalize` 内复活对象（RetainObject/SetAttr 自存）后级联仍无条件 `FreeObject`：UAF | `gc_unref.h` + `gc_destroy.cc` |
| 362 | 高 | native `__finalize` 抛 ALang 异常：异常逃逸 collect 轮清理，`collecting_/sweeping_/gcPendingFlag_` 永不清 → 所有 executor 卡死屏障，后续释放全部转入 deferred 永不完成（挂死 + 无界泄漏） | `gc_destroy.cc` `RunNativeFinalizer` |
| 363 | 高 | `EnsureNativeModuleLoaded` 缓存命中路径无条件 `GcUnref` 包装引用：同一进程第二次按需加载（如第二次 `Response.json()`）即释放模块命名空间，缓存表悬垂，GC 根走查/后续调用 UAF | `module_api.cc` + `fused.cc` 模块加载（已读码确证调用形状） |
| 364 | 高 | 原生方法调用把 `api->namespaceObj` 设为接收者且不还原：临时接收者释放后，后续命名空间级调用（如 `socket.tcpListen`）在已释放对象上 `GetAttr`（UAF）或状态落错对象 | `call.cc` 方法原生分支 |
| 365 | 高 | 所有权家族：`CallModuleFunction` 把调用者自己的参数数组当 VM 参数做 call-end 清理（复用参数即 UAF/double free）；消费式转换（STRING/BYTES/FUNCTION）不查 freed 集直接 free（`CallFunction` 复用参数数组即 double free）；`ApiFreeFunction` 不查 freed 集（SetAttr 后 FreeFunction 双重释放） | `module_api.cc` |
| 366 | 中 | DictIter 忽略回调停止请求（遍历总是到尾）；Dict/Set 遍历与 `GetAttr`/`SetAttr` attrs 哈希无容器锁（并行模式竞态）；`CallFunction`/`SpawnFunctionCoro` 负 argc 包装成巨型分配；`RegisterFunctionN` 空名解引用 | `module_api.cc` |

## P1：JIT/融合指令（#367–#376）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 367 | 高 | JIT 内联方法体把 `Inst_BinaryAddInt/SubInt/MulInt` 编成除法（case 落空落 DIV）；traced 构造器忽略实参、绑定类默认值（`Point(5,7)` 全部变 0） | `trace_recorder.cc` 内联与 NewObject |
| 368 | 高 | trace 内 park：嵌套调用 park 时 `CallFunctionAndReturn` 返回 void 且帧未弹，trace 继续执行，副作用 exit 把恢复 pc 写进错误帧；异常重放：fallback 调用异常被吞，从 startPc 重放 → 已提交副作用双份；fallback 调用丢默认参数 | `jit_runtime.cc` + `eval.cc` |
| 369 | 中 | JIT 守卫缺失家族：IR_VOID 回写使局部翻类型，下轮无 tag 守卫按位解释为 int（垃圾累加）；IR_STORE_ATTR/LOAD_GLOBAL 忽略 helper status（静默丢写/类型混淆）；arm64 下标消耗操作数寄存器污染流入 argRefs；零除从循环头重放已提交副作用；trace 内断点/行 hook 不触发；被驱逐 trace（含 mmap）park 至退出无界增长 | `jit_runtime.cc`、`trace_compiler*.cc`、`control.cc` |
| 370 | 高 | 类型特化局部运算信任注解无运行时检查：int 注解局部经 `/=` 变 float 后 `IncLocalInt/DecLocalInt/MulLocalInt` 把 double 位读成 int（垃圾值）；float 注解持 int 时 Float 变体读出 NaN | `bytecode_passes.cc` + `fused.cc`（已读码确证 fusion 无限制与 GetInt 无检查） |
| 371 | 中 | `StoreAttrImm` 越界静默丢弃属性写且漏 `NoteAttrValue`（attrsEverHeldGc 不置位 → 仅经该路径形成的引用环在 cycle 模式不可回收）；`LoadAttrImm` 异常类型（RuntimeError vs AttributeError）与私有访问检查同基础路径不一致 | `attr.cc` + pass 发射 |
| 372 | 高 | `BinaryAddReturn` 不关闭 open upvalue（闭包捕获悬垂/UAF）；`LoadLocalReturn` 模块级不停机（不置 pc，继续执行 return 之后语句）；两个融合 return 跳过返回类型注解检查与 FinishGraph | `fused.cc` return 族 |
| 373 | 高 | 比较语义三处不一致：fused 局部-常量字符串先比长度再比内容（`"b" < "aa"` 局部形式 true、表达式形式 false）；`CompareLocalLocalJumpFalse` 对 bool/bool、bytes/bytes 排序恒 false；基础比较对同 tag 非标量排序恒 true | `fused.cc`、`arith_compare.cc`、`vm.h` |
| 374 | 高 | finally 处理器泄漏家族：catch 路径内 finally 副本以 activeHandlers=0 编译而运行期该 try 的 finally/兄弟 handler 仍在臂上——其中 break/continue/return 不弹处理器（泄漏的 stale handler 吞掉同函数后续异常），其中 throw 使 finally 执行两次或落入兄弟 catch；外层 finally 内的 exit 重处理已退出内层（内层 finally 双执行）；同 try 内 catch 体抛出被兄弟 catch 捕获；graph 定义在 try 内不清 enclosingTries_ 边界 | `stmt_try_io.cc`、`stmt_control.cc`、`stmt_assign.cc` |
| 375 | 中 | TailCallSelf：省略的默认参数置未初始化（非融合形式填默认值）；无递归深度上限（尾递归死循环不报错）；跳过参数类型校验 | `fused.cc` + pass 检测 |
| 376 | 高 | for-range 单参特化无类型检查：`for i : range(2.5)` 循环 3 次、`range("x")` 静默 0 次（调用形式抛 TypeError）；内置调用打包歧义：仅关键字参数的 `sorted(key=f)` 编码为位置 1 参，VM 从栈上垃圾槽取内置描述符按低字节分发到随机内置（可能直接 exit）；≥2^20 元素的容器字面量与打包格式碰撞 | `stmt_control.cc`、`expr_call.cc`、`intrinsics.cc`（两处已读码确证） |

## P1：词法/解析/导入/缓存（#377–#384）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 377 | 致命 | `a : 5`（冒号后非类型）：`ParseTypeExpr` 返回 null 仅 ReportError 非致命，`MakeTypeDeclStmt` 解引用空指针崩溃 | `parser.cc` 类型声明 |
| 378 | 高 | 数字紧贴冒号后缀胶水：`5:str` 值变字符串 "5"、`5:bool` 变 false、`5:list` 生成坏常量在远处报 TypeError；`{1:intValue}` 重词法为块；前缀匹配无词边界 | `literal.cc` 字面量类型匹配 |
| 379 | 高 | 解析静默接受家族：下标未闭合在 EOF → 编出空模块 exit 0；残缺 try/catch 整条语句丢弃无诊断；`obj.5` 诊断后继续编译 exit 0；多行字符串续行用 strchr 找引号（`\"` 误终止）；f-string 插值内引号/花括号错切（`{"a}b"}`、`m["a\"b"]`）；`{}` 空插值吞文本（`%"a{}b"` → "ab"） | `parser.cc`、`lexer.cc` f-string |
| 380 | 中 | 缩进一行只弹一档：缩进块闭合后同词法行的下一语句挂进外层块（`y=2` 挂进 if a）；dedent 到不匹配档位静默接受；elif 链与嵌套 f-string 递归无深度守卫（栈溢出） | `lexer.cc` 缩进、`parser.cc` ParseIf |
| 381 | 高 | 用户函数/类名与内置函数同名 → 静默死代码：影子集只登记赋值与导入，function/class 定义与裸读不登记，调用与取值仍命中内置 | `expr_call.cc`、`expr_name.cc` |
| 382 | 高 | eval/exec 无法 import 源模块（entryDir 为空 → hash id 探测 `.al/.alc/.so` 全落空）；导入模块内 eval 读本模块全局、写入口模块全局（读写分裂） | `eval.cc`、`vm.cc` 名字同步 |
| 383 | 高 | 导入/eval 并发与失败路径家族：导入注册表与 `codes_` 无锁（并行首导入竞态/UAF）；编译失败毒化进程级 `compilingModules_`（后续误报循环导入）；仅 .alc 模块成环无限重执行至递归上限；大小写不敏感 FS 同文件双实例；目录名 `<mod>.al` 劫持解析；失败 init 泄漏锚定命名空间且重试重放副作用 | `import.cc`、`module_import.cc`、`compiler.cc` |
| 384 | 高 | 缓存失效面家族：依赖变更不失效导入者缓存（跨模块类默认值烤入子类 .alc）；移动/改名 checkout 后整个运行锚定缓存头里的旧绝对路径（导入失败/旧路径回栈）；删除源码仅剩 .alc 时静默执行已删模块字节码；stdlib 预编译失败被 `|| true` 吞掉；写非原子（截断原地写，头无校验和）；`--code` 在 cwd 建 `.alc`；`ClearCache` 未引号拼 shell（空格路径删错文件）；恶意 payload 无界分配（bytes/agg/module 计数不设界） | `bytecode_cache.cc`、`module_path.cc`、`import.cc`、`main.cc`、`build.sh` |

## P1：TLS/网络/治理（#385–#389）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 385 | 致命 | TLS 证书主机名从不校验（全库无 `SSL_set1_host`/X509 主机检查；libhv 仅链校验 + SNI）：A 主机持 B 主机受信证书握手成功；caBundle 加载失败静默回退系统信任库继续请求（钉错私有 CA 场景失效） | `http_hv.cc` SSL 上下文 + libhv openssl.c（已读码确证无主机检查） |
| 386 | 高 | 门控绕过家族：URL userinfo 含冒号且不带端口时门控截到最后冒号得到别名主机放行、libhv 连 `@` 后真实主机（`http://allowed.example:x@127.0.0.1/`）；路径规则不折叠大小写（macOS APFS 大小写变体绕过 deny）；tcpListen/udpBind 主机解析失败回退绑 `0.0.0.0` 而门控判的是名字（IPv6 字面量同型） | `capability.cc` `HostFromEndpoint`/`CanonicalizePath`、`socket_raw.cc` ResolveAddr |
| 387 | 高 | http 二进制 NUL 截断家族：staticFile 读全文件后 `MakeString(body.c_str())` 截断（PNG 第 8 字节即断，200 + 短体）；handler 返回 bytes 体被忽略发空体；client 响应体同型截断；chunk 回调同型；Cookie/Set-Cookie 被 libhv 移出 headers 模块又只拷 headers（永远拿不到）；`req["path"]` 含 query（文档路由配方 404） | `http_adapter.cc` staticFile/响应组装、libhv 解析器 |
| 388 | 高 | socket 挂死/UAF 家族：对端协程 close 不唤醒挂起的 `tcpRecvBytes`（op 5 不在唤醒列表，永久挂死）；tcpConnect 后读事件仍绑 connect 回调（保留连接方帧指针：早到数据丢字节或 UAF）；默认 echo 服务 EAGAIN 视为致命掐断连接、短写丢尾；端口越界包装（70000→4464）或误报 DNS；Linux 对端关闭后 `tcpSend` 触发 SIGPIPE 进程死亡 | `socket_adapter.cc`、`socket_raw.cc` |
| 389 | 中 | 治理一致性家族：`sys.exit` 门控下仍可被 catch（与 `exit()` uncatchable 不一致，SPEC 承诺门控 SystemExit 旁路）；保护信号在 `--no-eval` 独门模式被误拒（其余能力 doorsOpen 全开）；`CheckCapability("native.load", mod)` 走 toggle 分支绕过 allow-native 白名单（与真实加载判定相反） | `capability.cc`、`module_api.cc`、`intrinsics.cc` |

## P3：并发运行时（#390–#398）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 390 | 高 | 信号家族：`disableSignals` 唤醒挂起 waiter 缺 `SignalWaiterRetain`（PumpWaiter 成功路径释放 → resume 使用已释放内存，UAF）；native 回调内 `waitSignal` 被 nested-depth 拒绝后 waiter+timer 已注册成孤儿，永久重投忙旋；SIGUSR1 栈捕获在信号处理器内调 `backtrace()`（非 async-signal-safe，可死锁 malloc 锁）；SIGURG 预停每 500us 打进未注册 native 调用的非重启 syscall（假 EINTR） | `signal_module.cc`（disable 缺 retain 已读码确证）、`sysmon.cc` |
| 391 | 中 | channelSelect 破坏挂起发送者 FIFO：select 路径 recv 弹缓冲不补位，后到 send 超越已挂起发送者（SPEC 承诺不饿死，极端时永久饿死）；截止到期返回 `[-1,void]` 但 rendezvous 已提交（值已被对端取走） | `channel.cc` select/recv |
| 392 | 中 | 事件循环注册家族：AddTimer 注册失败回滚在锁外 `pop_back()` 弹掉他人表项（无关协程永久挂）；WatchFd 重绑失败内核/表不一致（Apple 臂 fd 永久哑）；Windows RunEventLoop 无锁遍历 timers；阻塞队列 >1024 饱和内联执行跳过池探针（watchdog 30s 误杀健康 VM） | `event_loop.cc`、`blocking_queue.cc` |
| 393 | 中 | 协程配额家族：`co` 校验失败路径不减 `liveCoroCount_`（配额被永久占用，后续全拒）；`SpawnFunctionCoro`（http handler 模式）完全绕过配额；`co mod.func()`/`co obj.attrFn()` 无 this 分支接收者槽滞留栈（逐次泄漏） | `spawn.cc` |
| 394 | 中 | 生成器并发 `next()` 无重入门：败者忙旋后返回胜者刚产出的值（重复产出）；yield 挂起档 cancel 受 2s 冻结阀限制（SPEC 承诺 ≤1 slice） | `generator.cc`、`drive.cc` |
| 395 | 高 | `time.sleep` 超过 ~49.7 天协程路径立即返回：`TimeAsyncContext::longSecs` 只声明从未赋值（calloc 为 0，sleep_for(0) 后立刻唤醒） | `time_adapter.cc` + `time_context.h`（已读码确证） |
| 396 | 高 | 模块数据竞争家族：json.parse 编解码经进程级全局 marker 指针（并行解析串改/悬垂读）；math.random 共享无锁 mt19937（竞态 + seed 复现性失效）；NdArray 无锁并发读写；字符串下标 anchor 缓存双字段非原子（跨 worker 错位）；path.expandUser 用非重入 getpwnam | `json_adapter.cc`、`math_adapter.cc`、`array_adapter.cc`、`attr.cc`、`path_adapter.cc` |
| 397 | 高 | os.spawn 管道 fd 不带 close-on-exec：后续子进程继承早期管道端 → `closeStdin()` 永不产生 EOF（wait 挂满超时）；`spawn.read()` 无上限且写者持续灌满时永不返回（主线程无界累积）；os.sleep 常驻占用 4 个阻塞 worker 之一（与 system/popen/wait/pty 共享），第 5 个定时任务延迟从 0.1s 变 3s | `os_adapter.cc` |
| 398 | 中 | pty 家族：read 超时截断到 int（2^32 变 0 立即返回、2^32-1 变无限等）；wait 对忽略 HUP 的子进程弃管（清 pid 后 kill/close 全失效，子进程存活）；rows/cols 不校验（0/负/65535+ 直接进 TIOCSWINSZ）；UTF-8 跨块拆断返回非法串（无 U+FFFD 替换） | `pty_adapter.cc` |

## P4：治理 CLI（#399–#401）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 399 | 高 | 扫描器缺口家族：符号导入（`import os.system as run2`）丢失 run.spawn 且报错误 native.load 名；层级导入（`import utils/helper`）与 stdlib 源模块不传递扫描（清单非门控超集）；exit.handler/terminal 两类能力永不入清单；词法致命仍 exit 0 + 空/部分清单（rc 键控宿主按"无能力"放行）；源内 NUL 截断扫描 | `capability_scan.cc` |
| 400 | 中 | 打包家族：打包应用首参 `run`/`--capability-scan` 在 SFX 分支前被截走（嵌入程序被绕过）；`AL_SFX_CACHE_DIR` 完全可控 + Windows 无属主校验 + 检查后读前 TOCTOU；缓存清理按裸前缀匹配（tag "foo" 误删 "foo-bar" 应用缓存）；exec 位写入侧从未设置（打包 helper 提取后无 +x）；`--pack -o <解释器>` 先截断输出再读源自毁 | `main.cc`、`self_extract.h`、`app_install.h`、`pack.cc` |
| 401 | 低 | CLI 选项家族：缺值吞掉下一 flag（`--allow-fs --allow-fs-write /data` 绑错值且不报错）；多余位置参数静默丢弃（Windows 手解析 vs Linux argp 分歧）；`--` 字面量按位置泄进 sys.argv | `options.cc` |

## P2：语言正确性（#402–#411）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 402 | 中 | 全局函数越界/溢出家族：range 计数器 `i += step` 回绕死循环（近 INT64_MAX 步长）；repr() 自引用容器无界递归栈溢出（print 有深度界，repr 没有）；iter() 于收缩 dict/set 越界读且 `operator++` 不钳 end；assert() 零参读越界栈槽 | `intrinsics.cc`、`call.cc` ReprValue、`iterator.cc` |
| 403 | 中 | 容器方法语义家族：filter 只认严格 bool true 与 if 真值相悖（`[1,2,3,4].filter(x => x%2)` 得空表）；join 分隔符 NUL 截断；sort/max 静默忽略传入比较器/key；-0.0 与 0.0 值相等但哈希不同（dict 双键/set 不可查，行为随表大小翻转）；同名类 type 键按名合并；slice 非整数参静默当缺省；list.sum 静默跳过非数值元素 | `list_methods.cc`、`dict_methods.cc`、`slot.h` 哈希/等值 |
| 404 | 高 | json 家族：JSONC 尾逗号后跟注释被拒（SPEC 自带示例即触发）；jsonc=false 接受 `1.`/`01`/字符串内控制符（cJSON 无语法检查）；stringify 深嵌套无界递归栈溢出（parse 有 1000 界，encode 无）；modify 嵌套重复键不拒（改到 parse 不可见的条目）；add 缺 value 插 null；`.col` 按字节计数；edit/scan 偏移按名义 UTF-8 长度（无效字节序列错位改错片段）；循环引用抛出路径泄漏迭代 pin | `json_adapter.cc`、`json_edit.cc` |
| 405 | 中 | re 家族：fullMatch 首匹配非全文时不回溯（`a|ab` 对 "ab" 返回 void）；零宽匹配按字节步进切碎多字节字符（split 出非法片段/findIter 中途静默停）；匹配上限/UTF 错误码一律当"无匹配"（与 sub 抛 RegexError 自相矛盾）；NUL 截断 pattern/subject；flags 不校验（非整静默 0、未知位丢弃）；group 索引截断/非整静默按 0；purge no-op、compile 每方法重编译（SPEC 承诺缓存） | `re_adapter.cc` |
| 406 | 高 | GB18030 尾字节索引差一：trail 0x80 落进 0x7E 槽位，126 个码点解码错误、126 个码点编码错位、126 个码点编码被替换为 U+FFFD（表由同一公式生成，槽 189 全 0） | `codec_adapter.cc` TrailIdx + 生成器同公式 |
| 407 | 中 | math 家族：sum/prod/clamp 把 int64 经 double 收集（>2^53 丢精度、近 INT64_MAX 转换 UB）；lcm 无溢出检查（回绕负/零）；统计函数把 dict/set 当空表（sum=0、mean 误报空）；pow 负底 NaN 指数误报 DomainError；seed 截断低 32 位 | `math_adapter.cc` |
| 408 | 中 | codec 编码家族：UTF-8 解码接受 F5–F7 头字节（>U+10FFFF 序列原样输出，SPEC 承诺拒绝）；UTF-16/GB18030 编码器对原始无效字节把 U+FFFD 的 UTF-8 字节写进非 UTF-8 输出；latin-1 编码器对坏头字节输出控制符并吞掉后继 ASCII；decode 结果 NUL 截断（encode 已修，往返不对称） | `codec_adapter.cc` |
| 409 | 中 | str/bytes 方法家族：for-in 字符串 O(n²)（无 anchor 缓存，20 万字符约 4 分钟）；find 负 start 静默失效（其他索引形式均支持负数）；eval env 同步 InternDeep 以 c_str 截断改写用户容器内字符串；`.length` 引导语引导到的 `.length` 属性访问再报错；kStringMethods 建议表含死名 | `attr.cc`、`string_methods.cc`、`vm.cc` 名字同步 |
| 410 | 中 | path 家族：relative 混合绝对/相对返回 ""（SPEC 承诺返回 to 本身）；format 接受任意容器返回 ""；baseName 非字符串 ext 静默忽略；full/parse 类函数多余位置参数静默忽略；POSIX 上 normalize/resolve 弹字面尾反斜杠；commonPath 根前缀/混用歧义；Windows 无宽路径守卫（非 ASCII 抛 RuntimeError）；全函数 NUL 截断 | `path_adapter.cc` |
| 411 | 中 | array 语义家族：matmul 跳过零左因子（0×NaN→0）；inverse/det 硬编码 1e-12 阈值（1e-20 尺度可逆阵误判奇异）；full 形状列表非整元素静默丢弃（`[2.5,3]` 变 1D）；1D set 三参把第二参当值（丢第三参）；linspace num<1 抛 TypeError（SPEC ValueError）；ndarray 非 list 抛 ValueError（SPEC TypeError）且 dict/set 误报"空表"；单参 reshape 推断列（SPEC 要求双参）；max/min 不传播 NaN；.T 快照与源互指成 rc 环岛 | `array_adapter.cc` |

## P5：SPEC 对齐 + 文档卫生（#412–#417）

| # | 风险 | 发现 | 代表位置 |
|---|---|---|---|
| 412 | 低 | fs SPEC 对齐家族：worker 路径错误缺 `.errno`/`.path`；open 在 EndNativeWait 后读 errno；FIFO 的 to-EOF 读抛 seek 失败（readFile 有流分支，readBytes/句柄 read 无）；isLink/stat.isLink 不展开 `~`；isWritable 对 0200 目录返回 true；chmod 接受负值/超 07777；父为文件时错误类型族不一致；truncate 后 stdio 读缓冲陈旧；SPEC f.write NUL 行与实现相反 | `fs_adapter.cc` + SPEC §16 |
| 413 | 低 | os/pty/signal/sys/time/debug/logging 对齐家族：popen 模式表过期；debug 断点每指令触发一次、hook 异常被吞、setTrace 返回函数改全局钩子（SPEC 承诺帧局部）；logging 未知级别静默关掉整条 logger 链；removeHandler 未附着抛 ValueError；StartBackend 重试假成功；sys.frame/processMemory int 截断；time 额外参数/NaN/超界时间戳；waitSignal 超时 32 位截断；enableSignals 部分应用；os.kill 负 pid 文案引导到 -1 广播；isatty 截断；chDir/chmod/hostname/pty 错误缺 `.errno`；Windows Ctrl+C 被吞 | 各模块 + SPEC 对应章 |
| 414 | 低 | socket/http 对齐家族：端口全程不校验（包装/误报 DNS）；相对/空 URL 打向 127.0.0.1:80；HEAD Content-Length 恒 0；响应阶段失败自动重发非幂等 POST；超时 uint16 秒截断（0.3→1s、65536→默认、负值 UB）且 `.timeoutSec` 失真；连接期超时报 OSError 非 TimeoutError 且 connectTimeout 上限 10s；头名 CRLF 未检（值已检）；cert/key/verify/caBundle 非法类型静默丢参；staticFile 扩展名大小写敏感/整读内存/FIFO 阻塞/无 Range；tcpRecv 对非连接对象返回 void（同族函数抛 TypeError）；accept fd 无 close-on-exec；udpBind 无条件 SO_REUSEADDR；错误路径 HttpContext/头 strdup 泄漏；body 未按 charset/压缩解码（SPEC 承诺 U+FFFD）；请求体/每请协程无上限 | `socket_adapter.cc`、`socket_raw.cc`、`http_adapter.cc`、`http_hv.cc` |
| 415 | 低 | 内置函数对齐家族：eval/exec 每调用追加 code 对象并重 intern 全部符号（无界增长 + 二次方变慢）；hex/oct/bin/format 结果常驻池化；enumerate 非整 start 静默 0；map 拒绝双列表（SPEC 记 `map(fn,*arrs)`）；sum 混排分组精度与 UB；input 前导零按八进制、空行返回 void 与 EOF 不可分；readLine(prompt) 拒字符串且 int 参数被忽略；exit(true)/exit("msg") 退出码 0；format 浮点 63 字符静默截断；repr float 6 位失真（`repr(1.0000001)=="1"`）与 str 不一致；fstr 对 void/函数/类渲染 `<unknown>`；chr 接受代理区产出非法 UTF-8（ord 回读 65533）；min/max 空/NaN 边角；zip/enumerate 返回物化列表 vs SPEC 迭代器 | `intrinsics.cc` + SPEC §15 |
| 416 | 低 | 编译器/注解对齐家族：返回注解容器名浅查（`: list` 接受任意对象，与参数注解严格性相悖）；注解推断不对称（`x : float = -5`、`x : int = 1 + 2` 跳过校验）；kw 调用静态拒绝聚合/void 默认值（位置形式可用）；注解变量被分支/普通重赋值改型后融合仍信任旧注解（#370 的编译侧根源）；CallMethodImm 名字索引 24 位无守卫；0b/0o 常量不去重（池膨胀）；dict 字面量重复键不诊断；模块级 return 编译不拒 | `types.cc`、`expr_call.cc`、`symbols.cc`、`stmt_assign.cc` |
| 417 | 低 | 文档/测试卫生家族：SPEC 函数指针计数 78 vs 实际 72；门控路径规则行未提 tilde 展开；scanner 票内字段名笔误（needs/capabilities）；6 处注释仍指向已删除接口（RegisterFunction 机制、RunFunctionToCompletion、plain CoroBlock 等）；`tests/probe_*.al` 5 个游离跟踪文件位于 tests 根（命名规范外）；`tests/array/` 内 4 个 list 测试错位；`token.cc` `_tokensStr` 缺逗号（End 越界读，潜伏）；method_names 死名（kSetMethods to_list/to_string、kStringMethods rFind/rStrip）与缺 byteLen；`test_annot_reassign_bypass.al` 缺 .expected；`instruction.list` TryEnter 打包注释过期 | SPEC、注释、tests 布局 |

---

## 修复阶段规划（所有者已批准）

| 阶段 | 内容 | 票号 |
|---|---|---|
| P0 | 本任务提交缺陷修复 + 守卫强化 + ABI 表述修正 | #344–#351 |
| P1 | 数据丢失/崩溃/内存破坏（fs、array、容器、GC、module_api、JIT、解析、导入、缓存、TLS/网络、治理） | #352–#389 |
| P2 | 语言正确性（全局函数、容器/模块语义家族） | #402–#411（穿插） |
| P3 | 并发运行时（信号/channel/事件循环/协程/数据竞争/pty） | #390–#398 |
| P4 | 治理 CLI（扫描器/打包/选项） | #399–#401 |
| P5 | SPEC 对齐批量（以 SPEC 为准；实现更合理的逐条改 SPEC） | #412–#417 |
| P6 | UT&ST 全场景覆盖矩阵（各单随修带转绿守卫；覆盖缺口另立独立守卫批次） | 全部 |

- 每票流程：探针复现 → 修复 → 守卫转绿 → `--only <触及类别>` 焦点回归 → 提交。
- 未复现票处理：逐条探针；无法复现的转 resolved 并附证据。
- 远端验证：每阶段批次后 bundle 同步远端 Linux/Windows 主机做焦点验证；平台特定修复随修随验；全部完成后三平台各一次全量 tests，全 PASS。

## 修复进度（2026-12-03 刷新）

每票的修复记录（方案、验证、逐提交号）在各票据文件内：`reviews/issues/issue_<n>_*.md`。批次级对应提交如下。

| 批次 | 状态 | 主要修复提交 |
|---|---|---|
| P0 #344–#351 | 完成 | `727e64c2` `61b8881a` `15a8d4d1` `e5c9d27b` `d405d453` `ca13ec7b` `7bd658b4` `96f8d04e`（守卫矩阵强化）；ABI 表述随 SPEC 修正提交落 |
| P1 #352–#356 | 完成 | `41847878` `daba1689` `6723cfca` `ac92f9ba` `a61e75c3` `84c1952e` `0dc61600` |
| P1 #357–#366 | 完成 | `db7aaac9` `d4ecd7e2` `01a30c87` `e3f825cb` `cbe4d6d9` `0564de47` `84c1952e` `0dc61600` |
| P1 #367–#376 | 完成 | `7fd63145` `ace31623` `b71864b9` `2d880c0d` `35c676f6` `539b4b46` `82430c88` `30ccaf83` `e5360e5f` `adf3f4ac` `6db37b3f` `8e550cfd` `7cd93dae` `4accd0c1` `639f4f8f` `73885c4b` `ddd713e5` `3d1565b7` `ff57c4d2` `c7c38e83` `50f8aaaa` |
| P1 #377–#384 | 完成 | `aa7fdb37` `64b9c79f` `d319322e` `d18ea3fa` `05d9dafb` `d4a3e4a1` `ad564010` `3fb579ee` `3e230338` |
| P1 #385–#389 | 完成 | `ce1bd7c8` `9337c4bc` `9e42fbae` `86d70b75` `6e5edb64` |
| P3 #390–#398 | 完成 | `61cef5a5` `9f9a23b5` `1a7a9f94` `a03f88f4` `7924fcd7` `31b981f4` `aee13ac5` `563fe184` `498e001c`（#398 Windows 臂已经实机编译+pty 套件+conpty UT 验证） |
| P3 #430（新发现"唤醒丢失"，定性为守卫侧非原子计数器竞态，运行时零丢失） | resolved | 守卫改逐句柄 wait + 移除 MAXPROCS 钉，COROTRACE 证据与对照实验入票 |
| P2 #402–#411 + #431 | 完成（#402 越界 `04029341`、#403 容器语义 `ae43cfd0`、#404 json `70a4ccd5`、#405 re `2659df6d`、#406 GB18030 `b174f45b`、#407 math `de7f5e9a`、#408 codec `18324390`、#409 str/bytes `5982e1eb`、#410 path `7585a943`、#411 array `ca4acd87`、#431 跨模块继承 hasattr+分发 `ad428b40`；#405/#408/#410 的 NUL 长度传递与 Windows 宽路径为记录在案的 ABI/平台延后项） | 完成 |
| P5 #412 | 完成 | `e748575b`（fs 对齐家族：worker 错误属性、FIFO 流式读、tilde 展开 isLink、chmod 范围、truncate 冲刷） |
| P5 #413 | 完成 | `bfb2a30d`（平台家族：debug 帧局部 tracer 与行变化门、logging 级别严格化、sys frame/exit/processMemory/sys.path、time 严格 arity 与 NaN/inf、signal 保留信号与原子 enable、pty errno 家族、SPEC zh/en 九处同步）；input EOF 回归随批次修复 `04819c7a` |
| P5 #414 | 完成 | socket/http 对齐家族（12 项：端口/URL scheme/HEAD Content-Length/禁自动重发/超时值域与 TimeoutError 分类/头 CR-LF/TLS 形参严格类型/staticFile MIME+常规文件门/recv 族 TypeError/accept CLOEXEC+udp 去重绑定/嵌套 park 泄漏/body U+FFFD+服务器 503·413 限流；连接期 10s cap 记录为 vendor 约束）；守卫 10 张 + SPEC zh/en 同步 |
| P5 #415 | 完成 | `5fcf302f`（内置函数家族：SPEC 对齐 + eval/exec 代码对象驻留复用） |
| P5 #416 | 完成 | `5256df63`（编译器注解家族：注解严格性与参数一致 + 打包调用字段守卫） |
| P5 #417 | 完成 | `58c99d06`（文档卫生家族：token 名表缺口 + 文档/测试布局清理） |
| P4 #399–#401 | 完成（代码侧；Windows 实机与远端 Linux 待验证批次） | `aae1d836` `2966632d` `58b18bd1`（#401 缺值吞 flag/`--code` 入口边界修复 + 域授权裸值归一，SPEC udp 夹具分离绑定与探测主机） |
| 编译器回归（#432 统一提交使类方法标量默认值落入非常量拒绝分支，全量重建 stdlib 预编译失败暴露） | tofix | `28adfd74`（BuildConstDefaultTree 补标量字面量分支，八形态复现 + 全量构建 + 聚焦回归通过）；UT resume_free 桩补新 api 槽位 `d1154209` |

### 上游协处理项

- **#427（class void 值 stale hash 崩溃）**：所有者已在 `da69989f` 以声明式 `classAttrNames` 槽位判别方案修复（覆盖四个加载面与反射 API 族，void 成为一等值）；本仓先前自修的两个提交在合入时移除，修复与守卫以上游版本为准。

### 新增任务（所有者 2026-12-03 指示）

1. **Windows pty（ConPTY）全场景自闭环验证与修复**：下游应用反馈 Windows 下 pty 模块大量异常与功能不全。要求以 ALang 自身驱动 pty 模块做全场景功能验证（pty 覆盖缺口 15 项：bytes 写、超时边界、HUP 忽略子进程、rows/cols 校验、UTF-8 跨块拆断等，对应票据 #398 与 P6 覆盖矩阵），修复全部已知与潜在问题；macOS 侧保证编译通过，Windows 行为待实机验证批次确认。
2. **tests 存量基线失败修复**（2026-12-03 完成）：`ut/unobserved_fault_format`（`4148cab4`，恢复被夹带 revert 的 position-less fault 打印）、`ut/cli`（`dd74f3af`，SaveStandalone 补写头部依赖段，同时修复打包应用冷启动）、`ut/resume_free`（`be52ca38`，stub 补 ThrowTypedErrorEx）、`gc/mem_suite`（`a035a511`，pty 读缓冲补 NUL 终止修堆越读 + MakeString/MakeBytes 重置陈旧 freed 守卫修 json churn 泄漏；`001ea067` 顺带修复 lsp/test_lsp_completion——parser 块语句行域延伸到闭括号）。基线甄别结果：`sys/test_sfx_app_tag`、`ut/http_serve` 随上述修复转绿，lsp 套件全绿。

### 新增任务 2 甄别与修复记录（2026-12-03 复核）

- 四例基线失败在当前 HEAD 全部通过（所涉修复此前批次已落库）：`ut/unobserved_fault_format`、`ut/cli`、`ut/resume_free`、`gc/mem_suite`（监控器全量 78 例通过，UTF-8 读取崩溃未复现）。
- `lsp/test_lsp_completion`：合入附带。`d319322e` 的悬空成员访问硬错误在 lsp 恢复模式下丢弃整条语句，包围 class/function 行区间塌缩，`this.` 补全退化为全局列表。修复：`ParseAttribute` 在 recovery 模式记录同文案非致命诊断并保持语句可解析（编译路径不变），票据 `reviews/issues/issue_429_lsp_dangling_member_access_recovery_20261203.md`。
- `ut/http_serve`：合入附带。`HttpHvRespondRequest` 增加 contentType 参数后 UT 未同步；UT 链接 http_hv.cc 需 openssl 头与库，tests/run.sh 增加 `$OPENSSL_INC`/`$OPENSSL_LIB` 运行时探测（pkg-config 及常见 keg 前缀），不落机器路径。修复提交 `c6ed27fd`。
- `sys/test_sfx_app_tag`：当前 HEAD 通过（3 轮），非存量失败。

### 剩余队列（2026-12-07 刷新，收尾态）

P0–P5 全部完成（P5 六张：#412–#417）。P5 收尾随批处理完成：#414 十二项全闭（守卫 10 张 + SPEC zh/en）；#433 定性为守卫侧燃烧器与 #405 语义变更冲突，运行时零缺陷，四张取消窗口守卫已换燃烧器转绿；tofix 验收 12 张（#306、#324–#333、#343）全部通过并转 resolved；#437/#438 两张守卫语义相悖票按现行规范处置（删除/对齐规范组合）；开放票复核一轮完成（#238/#290 双双转 resolved，#426 收窄为 partial 两项，#418 复探仍复现且 holder 归因 newborn birth pin，#263/#267/#279/#423 记录无变化）。

ABI 整备与 NUL 家族收口（2026-12-07）：`lang_module.h` 长度感知整备以单提交落库（MakeString 改 (data, len)、MakeBytes 去 api、Register 两槽去 N 后缀、CoroBlockWithCleanup2→CoroBlockWithAbandon、ThrowError 删除、GetEntryDirectory 移组；43 文件，committed-tree worktree 构建 + 16 类目四轮聚焦回归含 SPEC/UT/mem_suite 全绿，aui 侧按同哈希头文件同步并全量重编译）。随之闭合三张 P2 延后形态：#405 NUL（pattern/subject 长度传递 PCRE2、编译缓存键含长度、findIter 复制保真）、#408 decode NUL（输出长度承载；VM 侧 ConvertLangSlotToVmSlot 字符串转换改 strLen 权威，否则长度感知输出在边界仍被截断）、#410 item 7 NUL（15 入口 + format 字段 ValueError 拒绝，item 6 Windows 宽路径仍挂实机批次）。SPEC 同步：re 章节新增长度语义段、codec.decode 行改长度承载契约、http .body 行与 pty.write 说明的 NUL 截断描述改为长度承载（http .body 守卫期望同步更新为全载荷视图）。连带发现并修复 PopFrame 失败导入分支释放后读（#440，ASan 视角暴露的 pre-existing 缺陷）与 codec 陈旧断言（chr 孤立代理契约对齐）。AGENTS.md 新增提交消息行宽规则（每行 ≤100 列）并同步 commit-msg hook 强制；5 张历史单行 body 提交经 filter-branch 重写为多行形态（逐提交树哈希全等验证，force-push 由所有者执行）。

其后开放项：#426 partial（intMode 下标记录路径 + LoadAttr recordedClass 校验）；#418（stress 组合 walk 元组 island，holder 已定界 newborn pending list）；#263/#267/#279（Windows 实机批次）；#423（宿主 soak 复测）；P6 覆盖矩阵；三平台全量收尾（远端 Linux/Windows 验证随网络恢复另行安排增量同步）。#430 已定性守卫侧竞态并解决（SPEC §14.5 非原子读改写契约）。#431 已随 P2 批次完成（`ad428b40`）。#432/#434/#435 开发方修复已落树待验收（#435 修复 `ff35bb18`）。

## 修复进度（2026-12-08 刷新）

- **#426 resolved（三项全闭）**：item 1 = recorder intMode 快路径 + 新 IR 节点 IR_LOAD_SUBSCRIPT_INTMODE（元素读 intElements、无 tag 解码），x86/arm64 内联编译带 listData/intMode 字节/双边界三重运行时守卫，失配栈中性 side-exit（`db81ead6c`，拒绝记录时 FlushIntElements 方案——避免大整型列表紧凑表示永久降级）；item 3 = 五个记录点在 IR_LOAD_ATTR 节点 runtimeFuncId 记录接收者 classCodeIndex，JitLoadAttrInt/Float 增形参失配 status=2，x86 四调用点 + arm64 两调用点同步（`b8cf0b5a4`）；守卫 `test_jit_intmode_subscript_trace.al`（jitdump 三模式 + AL_JITSTATS 佐证）与 `test_jit_load_attr_class_guard.al`（多继承布局分化 + 同 tag 异槽场景）。item 2 此前已闭。连带修复陈旧守卫 `test_div_true_division.al`（真除法语义落库后注解严格化使 int 注解无法承接 float 结果，改 float 注解 + float 字面量初始化，`df6a2b631`）。
- **#418 定界入票（`e65fd7dea`）**：引用操作级证据（AL_REFNODE_TRACE）把泄漏定界为「M:N stress 下未配对的 SlotCopySlow/SlotAssignSlow 保留 + teardown 清理遗漏」；prune abandoned 判定、handout 管线、JIT 三方向证伪排除；"newborn pending list" holder 归因定性为 worker 退出 flush 晚于末次 prune 的噪声。修复留待后续会话，stress 跳过保留。
- **#442 新立**：方法形 __finalize 复活对象的二次死分发缺失（调度 result 容器滞留 rc=0 不销毁，与 #418 同型但免 stress 复现）；守卫按存活契约收窄。**#443 新立**：channelSelect waiter 条目陈旧解引用（M:N 并发 erase 后读失效 entry；ASan container-overflow 3/3 确定性，list 试验同点变 UAF，`detect_container_overflow=0` 功能全绿）；连带两处已验证加固落库（`0f7c004f5`：三点 mu 内 claim 协议 + deregister scan-break-rescan 重写），coroutine 类回归门暂被该票阻塞。
- **P6 批次 1（GC 10 + 协程 11，`085339e57`）**：五张守卫——`test_gc_finalize_method_revive.al`（方法形复活家族：首死复活/exactly-once/不 re-store/压力下存活，二次死按 #442 收窄）、`test_co_quota_more_shapes.al`（graph callee + 注解参数错配两形态配额释放 + ceiling/completion 往返）、`test_co_generator_race_next.al`（双协程并发 next 值严格分区 + ValueError 重入拒绝 + StopIteration 耗尽契约）、`test_co_module_fn_spawn.al` + `co_spawn_helper.al`（源码模块 co 生成：结果/并发/200 次体量）。其余缺口（finalizer 抛出族的面覆盖、诊断断言、SpawnFunctionCoro handler 模式、RSS 稳定性、cancel-during-yield 并行轮钉）留后续批次。
- **P6 批次 2-8（2026-12-08 会话）**：随批修复三单 + 十七张守卫——融合算术列表回退别名腐蚀修复（`fdac231d8`：`c += c` 存 invalid 元素、`x += c` 使 rhs local 变 moved-from，Slot 移动置源语义所致；守卫 list/dict/set 三张）；json NUL 长度承载修复（`42eb7206a`：parse 输入与 stringify 输出两侧，`\u0000` 解码截断为 vendor 只读限制另立 #446；守卫 json/re 两张）；path 严格参数修复（`a747e9cd0`：八入口多余位置参由静默忽略改拒绝；守卫 path/array/signal 三张）；守卫另及 math/codec 两张（`bf3a596fa`）、fs/os/pty 三张（`733b89391`）、socket/http 两张（`9bd47d008`，manual 监听器间歇饥饿立 #453，原 #447 撞号后迁移）、内置 arity 四张（`e14bc5b48`）。
- **编译器 UAF 修复（`7766eff36`）**：return/break/continue 遍历 enclosingTries_ 时 finally 内嵌 try 触发 vector 重分配，持引用/迭代器悬垂（确定性 ASan abort）；三处改逐次新鲜索引 + 守卫 `test_finally_nested_try_exit.al`。
- **P6 批次 9（缓存/导入/lexer/parser）**：CLI 切换旗标修复（`07b96dcef`：`-b/-r/-j` 误注册为必值选项吞掉脚本路径、占位符 `"?"` 被当代码串执行；改可选值契约，argp 表 OPTION_ARG_OPTIONAL + 守卫 `test_toggle_option_value.al`）；缓存守卫两张（`ed257ed52`：移动 checkout 重编译换锚 + disable 旗标绕过读写）；lexer/parser negative 对十一组。并发导入守卫编写中发现 **#449 新立**（`2936f0799`）：函数内 import 在两协程执行同一导入点重复初始化模块（moduleRegistry_ 装载即写、moduleCache_ 体完成才写，窗口内第二导入重复执行模块体；单实例契约破损，守卫待修复后补）。
- **P6 批次 10（治理）+ #389 复核（`234196b9`）**：#399/#400/#401 的十五项零覆盖已随修复提交守卫齐备（扫描器五族、CLI 九臂、打包同文件拒绝）；#389 三项一致性契约在当前 HEAD 全部成立（门控 sys.exit/exit() 旁路用户 catch、--no-eval 独门资源门全开、native.load 白名单查询+撤销胜授权），补守卫 `test_governance_consistency_contracts.al` 钉住，台账行转已验证。
- **#443 resolved（`b6cc58c5f`）**：真实缺陷点为 resolveDeadlineCases 发送分支 erase 后读 `it->consumed` 的迭代器失效解引用（ASan container-overflow 3/3 确定性；deadline 唤醒+条目未消费路径必经），erase 前快照两布尔即修复；票据原嫌疑（跨线程条目票据）经全站点复核证伪，claim 协议与 scan-break-rescan 加固保留。测试 5/5 绿、coroutine 聚焦双轮 185/185，**coroutine 类回归门恢复**。
- **#418/#445 交叉核对（票据内记录）**：两票同属 M:N stress + teardown 窗口家族但签名不同（未配对保留/泄漏 vs 已毒化槽失效写入/破坏），维持分立、协同定位；#443 单点编码失误修复先例提示全站点复核优先。#442/#445/#449 维持开放。
- **三平台同步验证与 Windows 缺口收口（2026-12-09 会话）**：Linux 全量 --fresh 终判 1599/1603→修复后仅剩 #444 与 stress flake 两张在立票（**#447 resolved**：池写非阻塞切片+取消逃逸，`8e…`；#448 本轮未触发）；Windows 十二个既往失败类目全数转绿——lsp 族 19 张全闭（als 的 Windows stdio 文本模式毁帧 → 二进制模式 + PathToUri 驱动器冒号 + UriToPath 工作区根 + 索引路径归一 + _popen 双引号包裹）、CLI/治理守卫平台化、os 空值环境注册表（Win32 空集即删除）、isatty 越界描述符 CRT 静默处理器、SFX 所有权检查接受提升会话的组属主（ssh 会话创建的目录属主为 Administrators 组）、app-tag 打包 argv 索引错位修复；CLI 切换旗标的 Linux argp 侧修复（OPTION_ARG_OPTIONAL 需非空 arg 名 + 短簇归一）。新立 #450（Windows http 连接阶段截止期不生效）与 #451（Windows 并行 socket 间歇家族）。Windows C++ UT 首轮 MSVC 构建极慢（每 harness 分钟级）与偶发临时目录竞态留待专批。
- **#444 收口（2026-12-10 会话）**：Valgrind 将 Linux 异常泄漏定位到 `Exception::Exception` 的 `message_` 拷贝。libstdc++ 快速传输移动赋值把旧缓冲区交换到被 `longjmp` 跳过析构的局部异常中。`00c657250` 在暂存前交换并析构旧传输记录，3 次投掷和约 140k 次投掷分别从 63B/2 blocks、4,138,603B/139,939 blocks 降为 0、40B/1 block；后者为一次性类元数据分配。Linux 两个 mem_suite 异常用例、Linux 守卫、macOS 守卫和 Windows 聚焦套件通过，#444 resolved。GC stress 下的预算边际失败在修复前后 A/B 一致，另行观察。
- **#451 收口（2026-12-10 会话）**：Windows WSAPoll 快照构造在未持有 `watchersMutex` 时读取 watcher vector，跨 worker 扩容/删除造成 `0xC0000374` heap corruption。`4b6e37245` 补充 watcher 变更唤醒，`77aadf62f` 将 Windows poll 快照完整置于 watcher 锁保护内。三个代表用例连续 20 轮、共 60 次全部通过，#451 resolved。

## 测试覆盖缺口（P6 输入，摘录）

各领域审计均产出逐接口覆盖矩阵，零覆盖场景包括但不限于：fs 句柄 24 项（readLine NUL/CRLF/超 4KB 行、truncate 后读、跨协程共用句柄）、fs 破坏性接口的链接拼写矩阵（本票 #346 修复范围）、os 26 项（system/popen/sleep 协程路径零覆盖、kill 广播矩阵）、pty 15 项（bytes 写、超时边界、HUP 忽略子进程）、signal 12 项、socket/http 30+ 项（端口边界、close 竞态、二进制体、Range）、json 20 项（深度、并发、NUL、重复键）、re 16 项（非 ASCII/NUL/病态模式零覆盖）、math/codec 40 项（acosh/atanh/erf 族零覆盖、GB18030 trail 边界）、array 25 项（fromBytes 零覆盖、越界断言零）、path 12 项（NUL/extra args 零）、list/dict/set 35 项（回调改容器、-0.0 键、sort(cmp) 零）、内置 45 项（每内置 arity 矩阵零）、编译器/lexer 25 项（后缀胶水、残缺 try、缩进错位零）、缓存/导入 15 项（依赖变更、移动 checkout、并发导入零）、GC 10 项（finalizer 抛/复活零）、协程 11 项（失败 spawn 配额、并发 next 零）、治理 15 项（符号导入、打包 hijack 零）。P6 按「接口 × 场景维度」矩阵补守卫，破坏性操作统一套用加固清单（普通/链接文件/链接目录/悬空/环/`~/`/尾分隔符/点段/NUL/空路径/fifo/硬链接/TOCTOU/Unicode/只读/部分失败 × 每个破坏性接口，断言拒绝 + 磁盘零变化）。
