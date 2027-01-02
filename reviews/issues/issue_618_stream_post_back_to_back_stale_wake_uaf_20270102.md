# issue_618: 连续调用流式 http.post 时协程被上一次调用遗留的唤醒恢复，读取已释放的请求上下文（崩溃、bad_alloc、截断）

- **类别**: 标准库 / http（流式 `http.post` 的唤醒生命周期）
- **风险**: 高（进程以 SIGSEGV 或 SIGBUS 结束，或抛出 `std::bad_alloc`；同一个缺陷的另一表现是响应体缺少末尾分片、请求失败。
  一个协程连续发起流式 POST 即可触发，不需要特殊时序）
- **日期**: 2027-01-02
- **状态**: open（守卫已写入仓库，修复前判负）

## 现象

协程里连续调用带 `chunkCb` 的 `http.post`，每次之间不停顿。数百次之后进程崩溃，退出码 139：信号是 SIGSEGV（多数）或 SIGBUS。
崩溃栈固定为 `HttpPost` → `HttpMakeResponseObject` → `HttpUtf8Sanitize`，运行在 M:N worker 线程上。另一种结局是 `RuntimeError:
native method 'post' failed: std::bad_alloc`，栈与上面相同。不崩溃的运行里偶见响应体比服务端返回的少一段：投递给回调的字节数与
响应体长度相同，都小于期望值。

在两次调用之间加入 5 毫秒停顿后不再崩溃，截断仍然出现。

## 复现测试用例

`tests/http/test_http_post_streaming_back_to_back.al`（仅用 `http` 与内置 `assert`，本机回环服务端，端口 19061）。

```
cd <checkout>
output/bin/al tests/http/test_http_post_streaming_back_to_back.al
```

修复前的三种输出：

```
[CRASH] why: SIGSEGV                       （退出码 139）
[CRASH] why: SIGBUS                        （退出码 139）
[AL3001] tests/http/test_http_post_streaming_back_to_back.al:62:8: AssertionError: back-to-back streaming http.post calls must each deliver the full body: call 387: delivered=319337 body=319337 expect=320000
RuntimeError: unhandled exception in coroutine: native method 'post' failed: std::bad_alloc
```

## 实测结果

macOS arm64 release 构建，2027-01-02，默认调度，服务端每次返回 320000 字节。

| 形态 | 运行次数 | 判负次数 | 判负的构成 |
|---|---|---|---|
| 连续 1000 次 | 6 | 5 | SIGSEGV 4 次，截断 1 次 |
| 连续 400 次 | 14 | 10 | SIGSEGV 7 次，SIGBUS 1 次，未捕获异常退出码 1 共 2 次 |
| 连续 100 次 | 7 | 2 | 崩溃 1 次，截断 1 次（第 3 次调用少了 663 字节） |
| 连续 400 次，每次之间停顿 5 毫秒 | 3 | 0 次崩溃 | 其中 1 次运行出现截断（第 387 次调用少了 663 字节） |
| 连续 1000 次，ASan 构建 | 5 | 0 | 插值改变了两边的时序，唤醒没有堆积 |

崩溃栈（macOS 崩溃转储，帧 3 至帧 9）：

```
HttpUtf8Sanitize(char const*, unsigned long)          libhttp
HttpMakeResponseObject(LangModuleApi*, HttpContext)   libhttp
HttpPost(LangModuleApi*, void*, LangSlot const*, int) libhttp
lang::vm::VM::InstCallMethod / InstCallMethodImm
lang::vm::VM::RunCoroSlice
lang::vm::VM::MnWorkerLoop                            M:N worker 线程
```

故障地址两次为 `0x1`（空指针加偏移），一次为已取消映射的地址（SIGBUS），一次使 `std::string::reserve` 收到无法满足的长度。

## SPEC 依据

SPEC 内置模块表中 `http.post(url, body, headers, chunkCb, timeout, connectTimeout)` 的约定：流式回调逐块接收响应体，返回的 Response
对象的 `body` 是投递给回调的全部内容。任何调用次数下每次调用都必须满足这一约定，进程不得崩溃。

## 根因方向

`modules/http/http_adapter.cc` 的 `HttpPost` 恢复路径。流式请求的每个数据块由工作线程投递一次唤醒；一次调用结束时该调用遗留的
唤醒没有被全部排空，随后的调用在停泊期间被这些陈旧唤醒恢复。恢复路径用唤醒携带的上下文指针构造响应（`HttpMakeResponseObject`），
这个上下文属于已经结束并释放的那次调用，读取它的响应体指针与长度就是释放后使用。三次崩溃都发生在本应走流式分支
（`ctx->streamShared` 非空）的调用上却走进了普通响应分支，与"上下文已失效、字段读到的是残留值"一致。

连续调用之间不停顿时唤醒才会堆积，与"每次调用之间停顿 5 毫秒后不再崩溃"的实测一致。截断不依赖停顿，是同一恢复路径上末尾
数据块的唤醒被收尾路径的排空吃掉、没有交给协程的表现。

## 影响

用流式 `http.post` 轮询或分页下载的客户端在一个协程里连续请求几百次就会崩溃。Linux 构建主机上本日全量套件的强制并行轮里，
`tests/http/test_http_post_streaming_stale_wake_reuse.al` 与 `tests/http/test_http_put_delete_patch.al` 在 25 秒内 4 次以 SIGSEGV
结束，栈为 `SlabAllocator::Alloc` ← `GcNew<HeapFrame>`，其中一次来自 http 模块投递的循环回调里的 `ApiSpawn`；这两个用例单独
直跑各 150 次没有复现。分配器的段错误在代码中记录为 slab 空闲链被破坏的表现，与释放后使用相符；两者是否同一根源没有证实。

## 修复方向

一次调用的全部唤醒都必须在该调用返回前排空，或者恢复路径必须校验唤醒携带的上下文就是本次停泊登记的上下文，不是则丢弃该唤醒。
收尾路径读取完成标志与排空队列必须在同一把锁内成对进行，末尾数据块要么投递给回调，要么让协程继续排空。

## 验收标准

1. `tests/http/test_http_post_streaming_back_to_back.al` 连续 20 次运行全部通过，每次运行退出码 0。
2. `tests/http/test_http_post_streaming_large.al`、`tests/http/test_http_post_streaming_stale_wake_reuse.al` 继续通过。
3. ASan 构建下该守卫没有 AddressSanitizer 报告。
4. `tests/http` 类目通过。

## 关联

#601 修复了流式 `http.post` 收尾窗口漏掉队列中分片的问题；本单的截断表现说明该窗口在修复后仍然存在，#601 的验收记录见
`reviews/issues/tofix_issue_601.md`。
