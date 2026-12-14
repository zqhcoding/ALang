# Issue #63: 泄漏验证首轮全量失败类收尾——MakeString/MakeBytes 孤儿、异常路径跳过 pcre2_code free、http marshal 退出竞态

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-16 审计方验收通过，见 `tofix_issue_63_resolved.md`；九类泄漏在 GC 收尾专项里全部完成）
- **严重度**: 低-中（每次触发泄漏一次；不影响行为正确性）
- **类别**: 原生资源生命周期（VM API 跟踪集合 / re 异常路径 / http 退出竞态）
- **发现途径**: #61/#62 修复的 Linux LSan 验证 + 泄漏验证首轮全量跑。对 #62 的「失败全集 = import sys」结论勘误：只有 import fs 的错误路径测试经 ThrowFsErrnoError 泄漏，与 sys 无关

## 泄漏类清单（LSan 实测，Linux ASan 构建）

**类 1：字符串扩展属性 strdup（每次 throw 一次）**

```
Direct leak of 39 byte(s):
    #1 ApiMakeString        lang/c/vm/module_api.cc:348 (strdup)
    #2 ThrowFsErrnoError    modules/fs/fs_adapter.cc:200   (.path 属性)
```

`ApiThrowTypedErrorEx` 的 STRING 属性走 `ExceptionAttrValue::FromStr(std::string)`
按值拷贝，原来 strdup 出来的指针没有人释放。`tests/fs/test_fs_errors.al`（仅 import fs）实测命中。

**类 2：ApiMakeBytes 缓冲孤儿（验证首轮 16 次命中的主体）**

```
Direct leak of 8/16/56 byte(s):
    #1 ApiMakeBytes         lang/c/vm/module_api.cc:362
    #2 FsReadBytes          modules/fs/fs_adapter.cc:1310
```

MakeString/MakeBytes 的堆副本只登记在返回槽里，不进调用范围跟踪集合
`s_langSlotOwnedStrings`。没有经过「转换（VM 接管）」或「参数清理」的孤儿槽全部泄漏。

**类 3：pcre2_code 异常路径跳 free（ReSub 系）**

```
Direct leak of 153 byte(s):
    #1 default_malloc       pcre2_context.c:59
    #2 pcre2_compile_8      pcre2_compile.c:10252
    #3 CompilePattern       modules/re/re_adapter.cc:156
    #4 ReSub                modules/re/re_adapter.cc:567
```

`DoSubstitute` 匹配出错时抛出 `ThrowRegexRuntimeError`，调用点上的 `pcre2_code_free`
被跳过。ReSub、ReSubN、RegexObj.sub 三个站点的形态相同。

**类 4：http marshal 退出竞态（4 测试命中）**

```
Direct leak of 10 byte(s)（strdup errHost，HttpHvResult 内）:
    #1 HttpDoRequestSync    modules/http/http_hv.cc:130
    #2 std::thread invoke   (worker)
```

worker 线程 post `HttpMarshalCtx{result}` 之后 `delete task`。如果进程在事件循环回调
消费之前退出，或者等待协程已被超时定时器恢复，marshal ctx 和 result 就泄漏了。Detached worker
按既有设计不可 join，这与 dlopen 句柄不释放的既定立场一致。

**类 5：fs 异步派发上下文孤儿（FsAsyncContext，6 测试命中）**

```
Direct leak of 28-43 byte(s):
    #1 FsReadFile/FsReadBytes/FsWriteFile   modules/fs/fs_adapter.cc（dispatch strdup）
```

`FsAsyncContext` 常规由恢复处理器释放。但 `CoroUnblock` 会解包帧上的 cleanup
entry，把 ctx 的交还给模块所有；如果 VM 正好在「完成已投递、恢复处理器还未执行」
的窗口退出，或者 worker 仍在飞行中时进程退出，ctx 就没有人释放。

**类 6：http in-flight worker 退出泄漏（4 测试命中）**

```
Direct leak of 10 byte(s):
    #1 HttpDoRequestSync    modules/http/http_hv.cc:174（errHost strdup，失败分类路径）
```

进程在 worker 完成失败分类期间退出（`errHost` strdup 之后、进入 getaddrinfo 之前），
detached worker 的 task 和半成品 result 就无主了。它与类 4 同属 http worker 退出问题，
但发生在 post 之前，marshal 注册表覆盖不到。

## 修复

| 文件 | 变更 | 覆盖类 |
|---|---|---|
| `lang/c/vm/module_api.cc` | 把 `ApiMakeString` 的 strdup 与 `ApiMakeBytes` 的 buf 登记进 `s_langSlotOwnedStrings`。转换路径（STRING/BYTES 分支）与 `CleanupLangSlotArgs` BYTES 分支补 erase，消费动作变成「释放+注销」。范围末尾由 `CleanupUnconsumedArgs` 释放剩余条目，这一步本来就覆盖 throw、错误返回、正常返回三种退出。`s_freedLangResources` 防双释，集合语义防重复槽。静态字面量手工槽不受影响 | 1、2 |
| `modules/re/re_adapter.cc` | 用 `Pcre2CodeGuard`（RAII，析构时 free）替换 ReSub、ReSubN、RegexObj.sub 三个站点的裸 `pcre2_code_free` | 3 |
| `modules/http/http_hv.cc` + `http_hv.h` + `http_module.cc` | 未消费的 marshal ctx 登记进 `g_pendingMarshals`（mutex 保护，worker 推入，回调在首行注销）。另建 worker 句柄注册表：`HttpHvDoAsync` 不再 detach，命名空间 `__finalize` 扫除阶段先 join 全部 worker；http 请求有 libhv 超时上界，join 有界，句柄按请求累积、扫除时删除。然后再扫 marshal：in-flight worker 的 task/result 不再无主，join 之后才完成的 worker，其 marshal 同样被扫除 | 4、6 |
| `modules/fs/fs_context.cc` + `fs_context.h` + `fs_module.cc` | `FsAsyncContextNew/Free` 接入活上下文注册表（mutex；Free 时注销，单点释放防双释）。模块命名空间 `__finalize`（`FsAsyncShutdownSweep`，init 时注册）在 ReleaseAll 释放遗留 ctx，覆盖"完成已投递但未恢复"与"worker 仍在飞行"两个窗口。sweep 之后才完成的 worker 仍然泄漏：fs 阻塞队列按设计不可 join，FIFO 可能永久等待，这是既定接受的边界 | 5 |

## 验证记录

- macOS：re + http 全部 0 失败（修复后）；全量回归结果记录在 tofix 单的终态里。
- Linux（Deepin 8C，ASan+LSan）：MakeString 修复的先行探针组（fs errors、#62 复现、
  socket 守卫×2、语义锚定探针）全部 0 泄漏；四类修复齐全后的验证全量终态见
  `tofix_issue_63.md`。
- Windows（WSA 路径）：socket/coroutine/sys 全部 0 失败。

## SPEC 引用

- §21.6（MakeString/MakeBytes 调用作用域所有权契约，6b032f2f 已成文）+ §21.3。本单与 #62 同族（MakeString 孤儿），并和
  #60/#61 一起属于 GC 收尾专项的原生资源生命周期审计。
