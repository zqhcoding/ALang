# 阶段 7A 审计报告：异常/错误处理、字节码缓存、模块系统、用户自定义原生模块 API

- **日期**: 2026-09-23（macOS arm64，Apple M4，release + ASan 双构建）
- **基线**: HEAD `33c2e82e`，工作树干净；基线套件 970/970 全绿 + SPEC 全 PASS
- **真值**: `A_LANG_SPECIFICATION.md`（§18.1 异常 / §12 模块 / §20 字节码缓存 / §21 原生模块 / §26 错误格式 / §27 异常目录）

---

## 1. 阶段总结

| 项 | 数量 |
|---|---|
| 新增测试文件 | 19（4 GREEN + 8 RED 守卫 + 2 现状钉 + 5 原生 API GREEN） |
| 新增 fixture | `tests/native_module/api_probe_mod.cc`（19 个探针函数，独立于既有守卫 fixture） |
| 高缺陷 | 1（#82 反射绕过私有保护） |
| 中缺陷 | 3（#75 类型过滤失效 / #80 缓存完整性 / #83 `and` 解析 DX，后者归低亦可） |
| 低-中缺陷 | 2（#76 throw 容器字面量 / #79 未捕获格式漂移） |
| 低缺陷 | 3（#77 catch function / #78 SPEC 过期 / #81 dump 解码） |
| SPEC 歧义/观察 | 3（见 §6） |
| 合规项 | 22 项全过（见 §4），含 §21.4 违例形态 ASan 0 报告 |

**回归结论**：主套件双轮 986/975/11（两轮失败集仅 1 项互换；parser 守卫加入前），终轮（含全部 19 文件）987/976/11 = 7 张本阶段 RED 守卫（设计态）+ 4 项既有环境抖动（`park_registry_dedup`/`stdout_park` 族/http 流媒体/gc 负载；`state` 轮间互换）。`park_registry_dedup` 经 git stash 干净树复测确证为既有失败（与本阶段改动无关，属上游 stdin/park 系列提交域，见 §6 观察项 ①）。SPEC 双轮全 PASS；Cache 三套件（consistency/flat-name/dump-class）PASS；新增测试 ASan 0 报告。

---

## 2. 缺陷清单（按风险降序）

| # | 风险 | 分类 | 标题 | 守卫（状态） |
|---|---|---|---|---|
| 82 | **高** | VM 访问控制 | 反射四件套（getattr/setattr/hasattr/vars/dir）绕过私有成员保护；setattr 可从外部改写模块/类私有状态（vm.cc:11567 直达 FindObjectAttr/SetObjectAttr，无 CheckPrivateAccess；对照下标路径 vm.cc:5744 有校验） | tests/module/test_reflection_private_bypass.al（RED） |
| 75 | 中 | VM 异常过滤 | `catch e : list/dict/set/<类名>` 全部 miss：InstTypeCheck 用 GetSlotTypeStr（SlotObject→"object"），与 type().name 解析链分叉（vm.h:2207 / vm.cc:18535） | tests/exception/test_typed_catch_container.al（RED） |
| 80 | 中 | 缓存健壮性 | .alc 载荷零完整性校验：截断→SIGABRT（no executable code 逃逸 terminate）；位翻转→垃圾字节码执行/误导归因；ReadString/count 无上限 | tests/cache/test_alc_corruption_robustness.al（RED） |
| 76 | 低-中 | 解析器 | `throw [1,2]` 编译为裸 rethrow（静默重抛在途异常）；`throw {"k":1}` 误报 invalid type annotation（parser.cc:2038 `{`/`}` 排除 + list 形态 ParseExpr 返空） | tests/exception/test_throw_container_literal.al（RED）+ tests/error/test_throw_dict_literal_compile.al（钉） |
| 79 | 低-中 | VM 诊断 | 未捕获报告漂移：Exception 根实例 RuntimeError 前缀 + 位置重复；裸值类名 laundering；test_throw_error.expected 原始 pin 因子串匹配失效 | tests/error/test_uncaught_exc_instance_format.al（钉） |
| 77 | 低 | 解析器 | `catch e : function` 解析拒绝（§18.1.5 清单明文含 function） | tests/exception/test_catch_function_filter.al（RED） |
| 78 | 低 | SPEC 同步 | §18.1.5 规则 6 称 finally-return 吞异常未实现，实现已实现（test_finally_edge_cases case 5 已固定该行为）；test_exception_types.al:4 注释过期 | 既有测试即证据 |
| 81 | 低 | 诊断输出 | dump 以旧 `<<20` 布局解码 Inst_TryEnter（catchPc=24576 应为 6；bytecode_cache.cc:486/792-796） | tests/cache/test_tryenter_dump_decode.al（RED） |
| 83 | 低 | 解析器 DX | `and`/`or` 非运算符（§15 明文 &&/||）但报错无引导（"expected '{': [Identifier: and]"）；`not` 是关键字而 and/or 不是 | tests/parser/test_and_or_guiding_error.al（RED） |

---

## 3. 测试用例集合（存放路径）

**tests/exception/**：`test_catch_order_mro.al`（G）、`test_panic_recover_basics.al`（G）、`test_exit_code_relay.al`（G）、`test_typed_catch_container.al`（R）、`test_throw_container_literal.al`（R）、`test_catch_function_filter.al`（R）
**tests/error/**：`test_throw_dict_literal_compile.al`+.expected（钉）、`test_uncaught_exc_instance_format.al`+.expected（钉）
**tests/cache/**：`test_alc_corruption_robustness.al`（R）、`test_tryenter_dump_decode.al`（R）
**tests/module/**：`test_reflection_private_bypass.al`（R）
**tests/native_module/**：`test_api_probe_contract.al`（G）、`test_api_probe_throw_attrs.al`（G）、`test_api_probe_ret_arg.al`（G 钉）、`test_api_probe_coro_yield.al`（G）、`test_api_probe_import_error.al`（G）+ `api_probe_mod.cc`、`libBrokenNative.dylib`、build.sh 扩展
**tests/parser/**：`test_and_or_guiding_error.al`+.expected（R）

---

## 4. 合规矩阵（验证通过面）

**异常/错误处理**：声明序首匹配（Exception 先于 ZeroDivisionError）。MRO 子类匹配（ArithmeticError 接 ZDE）。不匹配时上抛并保持类型与值（`type=int val=42`）。非异常类名过滤器合法且穿透。`RuntimeError` 不再捕获 IndexError（§27.2 迁移行为已固定）。finally 四路径 + IOC 嵌套序 + break/continue/return 交互（阶段 5 守卫在场）。rethrow 三态（ExceptionInfo 重建含 extAttrs / no-active RuntimeError / recover 后 no-op）。SystemExit：`exit(N)` 与 `sys.exit(N)` 双路径的 `.code` 可读、可捕获，丢弃后可恢复，裸 throw 中继退出码（既有守卫）。panic：绕过全部 catch（含 typed）、finally 运行、recover 返回载荷、嵌套消费顺序正确、无 panic 返回 void（§13.6.1 全对齐）。未捕获时退出码 1。错误输出到 stdout，含 `^~~~` 跨度与 `<cached>` 语义（§26.1，静态核实 std::cout）。FileNotFoundError 带 `.path` extAttr。AssertionError 可捕获且带自定义消息。

**字节码缓存**：staleness 四态（内容同长变化经 hash 判定、变长经 size、仅 touch 经 mtime、双轮命中）；`--bytecode-cache=disable` 时不写入缓存文件；try/catch/finally 程序缓存往返输出逐字一致；零字节或垃圾头部均能优雅重编译；`kCacheVersion=1` 失配即重编译。

**模块系统**：搜索顺序（当前文件目录 → 入口目录 → AL_MODULE_PATH → bin/../lib）；AL_MODULE_PATH 生效；编译期私有拒绝（模块 `_x`/类 `_attr`，含原生类实例）；缺失模块编译期致命不可捕获（§26.2 合规）；**运行时 ImportError 可捕获**（垃圾 dylib 致 dlopen 失败）；垃圾插件类注册失败时优雅转为 NameError；原生类继承编译期拒绝带引导（§7.11，#28 回归在场）。

**原生模块 API（LangModuleApi v3）**：版本握手可见；MakeObject+SetAttr 往返；ListAppend 容器消费路线；MakeFunction/CallFunction/FreeFunction retainer 语义 + GC 压力下结果完整；ThrowError/ThrowTypedError/ThrowTypedErrorEx 三态（位置、MRO 匹配、INT/FLOAT/STRING extAttrs 全部可读）；RetainObject 跨 50 轮 GC 压力存活 + ReleaseObject 转移；MakeNativeIterator 驱动 for-in（destroy-once 由既有守卫覆盖）；CoroBlock+PostEventLoopCallback 恢复（777 往返）；**嵌套 native 调用内 yield 被拒绝，RuntimeError 可捕获**；Make* 未消费项扫除（ASan 0 泄漏）；**§21.4 违例形态（直接返回 args[i] 的 STRING/BYTES/FUNCTION）ASan 0 UAF/0 泄漏**，指针身份防御覆盖全类型。

**原生类插件**：编译期私有拒绝、未知方法 AttributeError、继承拒绝守卫、垃圾 .so 优雅失败。

---

## 5. 设计评审：LangModuleApi 对标业界

对标基准：CPython C-API（含 limited API/abi3）、Lua C API、Node N-API、Erlang NIF、JNI、PHP Zend、WASM host API（wasmtime）。

### 5.1 更优（ALang 先进，业界少有）

1. **调用末扫除（CleanupUnconsumedArgs + 跟踪集合）**：模块侧未交给 VM 的 Make* 缓冲在调用结束自动回收。CPython/Lua 中等价失误 = 永久泄漏；N-API 需要 HandleScope 纪律。ASan 实证 0 泄漏。建议保持并在 SPEC §21.6 强化示例。
2. **指针身份防御**：直接返回 args[i]（§21.4 明令禁止的违例）会被 ConsumeLangSlotGCRef 指针集合安全处理（ASan 0 UAF，本阶段 §21.4 三类型形态实测）。业界多数 API 此类违例直接 double-free。这种误用不崩溃的防御纵深值得在文档中推广。
3. **扁平 LangSlot 值传递**：值语义零封送开销，优于 N-API 的每访问一次 opaque-handle 调用；与 Lua 虚拟栈索引相比无栈平衡纪律负担。
4. **双模式阻塞 I/O**（§13.7）：同一函数签名按调用上下文自动协作阻塞/让出，优于 Node 的 sync/async 双 API 体系与 Erlang dirty-NIF 的显式分流。

### 5.2 持平（差异合理）

5. kwargs（RegisterFunctionN）≈ CPython METH_FASTCALL|METH_KEYWORDS；kw 缺参以 Void 槽标记，可辨析。
6. 原生迭代器（MakeNativeIterator + destroy 恰好一次）≈ Python tp_iternext/dealloc 契约，且 nativeCtx 不持 GC 引用的规则明确。
7. Typed throw + extAttrs ≈ PyErr_SetObject 自定义异常 + 属性；MRO 匹配任意 className 可用。
8. ABI 版本常量 + 结构体尾部追加约定 ≈ 主流演进策略（但见 5.3-3）。

### 5.3 更差 / 需改进（按用户授权「自由调规格」，逐项修订建议）

1. **跨 dlopen 边界的 C++ 异常作为唯一错误通道**【最大偏差，建议立规格修订】。业界主流全部是返回码 + pending-error（CPython NULL+PyErr、Lua 返回码、N-API napi_status、Erlang NIF 返回 term、JNI pending exception）。ALang 的 Throw* 直接 throw C++ 异常穿过 dlopen 边界：(a) 要求模块与 VM 同 C++ 工具链/异常 ABI（clang 与 MSVC、不同 libstdc++ 版本混用即未定义行为）；(b) 部分 unwinding 表在跨边界场景缺失；(c) 排除了纯 C 模块。**修订建议**：LangModuleApi 增加 status 形态（`LangSlot` 返回值 + `api->LastError`/或 `int` 返回 + out 参数），异常形态保留为 C++ 便利层；至少先文档化「模块必须与 VM 同编译器构建」并在 CI 双工具链验证。
2. **GC 长持有契约的机械防护缺口**：MakeObject 仅靠 marked=true 保护返回瞬间；跨 GC 长持有依赖模块自觉 RetainObject（§21.7 规则 4 自认灰区）。N-API 的 HandleScope 局部性模型对此更稳。**建议**：debug 构建加「未 Retain 的对象跨 sweep 引用」检测钩子，或 SPEC §21.7 给出强警示示例。
3. **无稳定 ABI 承诺**：.dylib/.so 与 VM 同构建（未版本化、依赖头部布局）。N-API 跨 Node 版本免重编、CPython abi3 子集。v0.x 阶段可接受，但「无兼容包袱」恰是定义稳定 ABI 窗口的时机。**建议**：宣布 LangModuleApi 布局冻结线（新增仅尾部追加 + version 递增规则成文）。
4. **模块生命周期无 deinit 回调**：CPython m_free / Erlang load-unload 存在；ALang 靠 GC finalizer + 退出扫除（#61/#63 已收尾）。**建议**：可选 `LangModuleDeinit` 入口，退出扫除前调用。
5. **dlopen 句柄永不释放**：无模块卸载（业界同样普遍偏弱），RTLD_LAZY 合理，记录即可。

> 以上 5.3-1 已具备立单条件，随 7B F2 统一编号（避免 7A/7B 编号交错）；5.3-2/3/4 建议在 7B 内置模块设计评审的横向维度（⑤资源生命周期、⑦协程集成）一并定论。

---

## 6. 观察项 & SPEC 歧义（非缺陷）

1. **并行运行时既有抖动族**：`coroutine/test_park_registry_dedup.al`（纯树复测亦挂/失败）、`stdout_park` 族、`test_state`、http 流媒体、gc 大字符串，均对 M:N 调度时间敏感。其中 park_registry_dedup 域与上游近期 stdin/park 提交（`b70c81cd`/`cc67f8cc`）相邻，建议开发方优先排查（非 7A 引入）。
2. **SPEC §20 未记载 `-f/--from-cache` standalone .alc 执行语义**（跳过源校验、陈旧字节码照常执行）。属刻意部署特性，建议 §20.4 增补。
3. **`catch e : <自定义类名>` 为合法过滤形状**（MRO 匹配任意 className，探针实证），§18.1.5 类型清单未明示用户类名可作过滤器。建议 SPEC 补一句（与 #75 修复同提交）。
4. `catch e : int` 对抛出的 bool 不匹配（GetSlotTypeStr 严格区分），与 §15 类型严格性一致，非缺陷。
5. `not` 是关键字一元运算符而 `and`/`or` 不是（#83 的不对称根源），选定方案 (b) 时一并写入 §15。

---

## 7. Linux / Windows 手动验证清单（待远程环境）

1. `bash build.sh`（或 `build.ps1`）+ `bash tests/run.sh --double`：全量双轮，核对 6 RED 与已知抖动项（Windows 上 stdout_park 族按 SKIP 约定）。
2. `tests/native_module`：build.sh 的 .so 构建（g++/MSVC）、`api_probe_mod` 五测试、既有 11 测试零回归。
3. **Linux ASan/LSan 权威泄漏验证**：新 fixture 全部用例（尤其 `test_api_probe_ret_arg`/`makeUnconsumed`/retainer 族）。macOS 无 LSan，Linux 是唯一无豁免的判定平台。
4. `test_alc_corruption_robustness.al`：截断/翻转形态的平台无关性（纯 ALang fs/bytes 操作，理论无平台差）；确认 SIGABRT 形态在 glibc 下以相同栈复现（为 #80 修复提供第二平台证据）。
5. `test_tryenter_dump_decode.al`：dump 解码跨平台一致（应一致，纯常量渲染）。
6. `catch e : function`（#77）编译拒绝消息在 MSVC 构建下的一致性。
7. 垃圾 dylib/so 的 dlopen/LoadLibrary 失败路径（`test_api_probe_import_error` 的 .so 变体，当前 committed 文件为 .dylib 形态，Windows/Linux 需同名扩展分支）。

---

## 8. 结论

阶段 7A 审计完成：9 张 issue 单（1 高 / 3 中 / 2 低-中 / 3 低）+ 19 个已入库测试 + LangModuleApi 设计评审专章。

**验收后记（2026-09-27）**：9 张单全部修复完成（#75–#83 resolved，含 #84 真根因连带修复），守卫 15/15 转正，主套件双轮 1012/1012 全绿；文件层按 §3.2.1 以 `tofix_issue_N_resolved.md` 完成（详见 `reviews/issues/summary.md` 阶段 7 验收节）。本报告"待开发方修复"表述至此全部兑现。
