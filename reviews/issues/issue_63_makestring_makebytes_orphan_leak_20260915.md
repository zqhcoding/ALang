# Issue #63: 泄漏门禁首轮全量失败类收口——MakeString/MakeBytes 孤儿、pcre2_code 异常路径跳free、http marshal 退出竞态

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-16 蓝军验收通过，见 `tofix_issue_63_resolved.md`；九类泄漏收口于 GC 收口专项）
- **严重度**: 低-中（每次触发泄漏一次；行为面无损）
- **类别**: 原生资源生命周期（VM API 跟踪集合 / re 异常路径 / http 退出竞态）
- **发现途径**: #61/#62 修复的 Linux LSan 验证 + 泄漏门禁首轮全量跑。#62 的「失败全集 = import sys」结论勘误：仅 import fs 的错误路径测试经 ThrowFsErrnoError 泄漏，与 sys 无关

## 泄漏类清单（LSan 实测，Linux ASan 构建）

**类 1：字符串扩展属性 strdup（每次 throw 一次）**

```
Direct leak of 39 byte(s):
    #1 ApiMakeString        lang/c/vm/module_api.cc:348 (strdup)
    #2 ThrowFsErrnoError    modules/fs/fs_adapter.cc:200   (.path 属性)
```

`ApiThrowTypedErrorEx` 的 STRING 属性走 `ExceptionAttrValue::FromStr(std::string)`
按值拷贝，原 strdup 无人释放。`tests/fs/test_fs_errors.al`（仅 import fs）实测命中。

**类 2：ApiMakeBytes 缓冲孤儿（门禁首轮 16 命中的主体）**

```
Direct leak of 8/16/56 byte(s):
    #1 ApiMakeBytes         lang/c/vm/module_api.cc:362
    #2 FsReadBytes          modules/fs/fs_adapter.cc:1310
```

MakeString/MakeBytes 的堆副本只登记在返回槽里，不进调用范围跟踪集合
`s_langSlotOwnedStrings`；凡未经「转换（VM 接管）」或「参数清理」的孤儿槽一律泄漏。

**类 3：pcre2_code 异常路径跳 free（ReSub 系）**

```
Direct leak of 153 byte(s):
    #1 default_malloc       pcre2_context.c:59
    #2 pcre2_compile_8      pcre2_compile.c:10252
    #3 CompilePattern       modules/re/re_adapter.cc:156
    #4 ReSub                modules/re/re_adapter.cc:567
```

`DoSubstitute` 匹配错误时 `ThrowRegexRuntimeError` 抛出，调用点 `pcre2_code_free`
被跳过。ReSub/ReSubN/RegexObj.sub 三站点同型。

**类 4：http marshal 退出竞态（4 测试命中）**

```
Direct leak of 10 byte(s)（strdup errHost，HttpHvResult 内）:
    #1 HttpDoRequestSync    modules/http/http_hv.cc:130
    #2 std::thread invoke   (worker)
```

worker 线程 post `HttpMarshalCtx{result}` 后 `delete task`；事件循环回调消费前进程
退出（或等待协程已被超时定时器恢复）→ marshal ctx + result 泄漏。Detached worker
按既有设计不可 join（同 dlopen 句柄不释放的既定立场）。

**类 5：fs 异步派发上下文孤儿（FsAsyncContext，6 测试命中）**

```
Direct leak of 28-43 byte(s):
    #1 FsReadFile/FsReadBytes/FsWriteFile   modules/fs/fs_adapter.cc（dispatch strdup）
```

`FsAsyncContext` 常规由恢复处理器释放；但 `CoroUnblock` 会解包帧上的 cleanup
entry（ctx 交还模块所有），若 VM 在「完成已投递、恢复处理器未及执行」窗口退出，
或 worker 仍在飞行中退出，ctx 无人释放。

**类 6：http in-flight worker 退出泄漏（4 测试命中）**

```
Direct leak of 10 byte(s):
    #1 HttpDoRequestSync    modules/http/http_hv.cc:174（errHost strdup，失败分类路径）
```

worker 完成失败分类（`errHost` strdup 后进 getaddrinfo）期间进程退出——detached
worker 的 task + 半成品 result 无主。与类 4 同属 http worker 退出面，但发生在
post 之前，marshal 注册表覆盖不到。

## 修复

| 文件 | 变更 | 覆盖类 |
|---|---|---|
| `lang/c/vm/module_api.cc` | `ApiMakeString` 的 strdup 与 `ApiMakeBytes` 的 buf 登记进 `s_langSlotOwnedStrings`；转换路径（STRING/BYTES 分支）与 `CleanupLangSlotArgs` BYTES 分支补 erase——消费即「释放+注销」，范围末 `CleanupUnconsumedArgs`（本就覆盖 throw/错误返回/正常返回三种退出）释放剩余；`s_freedLangResources` 防双释；集合语义防重复槽；静态字面量手工槽不受影响 | 1、2 |
| `modules/re/re_adapter.cc` | `Pcre2CodeGuard`（RAII，析构 free）替换 ReSub/ReSubN/RegexObj.sub 三站点裸 `pcre2_code_free` | 3 |
| `modules/http/http_hv.cc` + `http_hv.h` + `http_module.cc` | 未消费 marshal ctx 登记 `g_pendingMarshals`（mutex 保护，worker push / 回调首行注销）；**worker 句柄注册表**（`HttpHvDoAsync` 不再 detach）——命名空间 `__finalize` 扫除时先 join 全部 worker（http 请求有 libhv 超时上界，join 有界；句柄按请求累积、扫除时删除）再扫 marshal——in-flight worker 的 task/result 不再无主；join 后才完成的 worker 其 marshal 亦被扫除 | 4、6 |
| `modules/fs/fs_context.cc` + `fs_context.h` + `fs_module.cc` | `FsAsyncContextNew/Free` 挂**活上下文注册表**（mutex；Free 即注销，单点释放防双释）；模块命名空间 `__finalize`（`FsAsyncShutdownSweep`，init 注册）在 ReleaseAll 释放遗留 ctx——覆盖「完成已投递未恢复」与「worker 仍飞行」两窗口；sweep 后完成的 worker 仍泄漏（fs 阻塞队列按设计不可 join，FIFO 可能永久等待——既定接受面） | 5 |

## 验证记录

- macOS：re + http 全分类 0 失败（修复后）；全量回归见 tofix 单终态。
- Linux（Deepin 8C，ASan+LSan）：MakeString 修复先行探针组（fs errors / #62 复现 /
  socket 守卫×2 / 语义钉测）全 0 泄漏；四类修复齐后的门禁全量终态见
  `tofix_issue_63.md`。
- Windows（WSA 路径）：socket/coroutine/sys 全分类 0 失败。

## SPEC 引用

- §21.6（MakeString/MakeBytes 调用作用域所有权契约，6b032f2f 已成文）+ §21.3；与 #62 同族（MakeString 孤儿），与
  #60/#61 同属 GC 收口专项的原生资源生命周期审计。
