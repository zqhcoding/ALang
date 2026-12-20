# Issue 481: [原生模块/低] http 客户端连接失败后释放上下文时中止进程（见到一次，未能复现）

- **分类**: 原生模块（http 客户端 / 错误路径）
- **风险**: 低，暂按低评估。目前只见到一次，之后约 1800 次同类调用没有再出现。出现时的中止信息是 malloc 报告“释放了一个未分配的指针”，说明某个上下文字段在没有有效值的时候被释放。
- **日期**: 2026-12-13
- **状态**: open

## 现象（实测）

release 构建，运行一个对 `127.0.0.1:<port>/delay/3` 发起 `http.get` 和 `http.post` 的脚本（带 `timeout`、`connectTimeout` 关键字参数），端口上的延迟服务进程刚刚启动、还没有开始监听。进程以 SIGABRT 结束（退出码 134），中止回溯的要点如下：

```
libsystem_malloc  malloc_report
libsystem_malloc  ___BUG_IN_CLIENT_OF_LIBMALLOC_POINTER_BEING_FREED_WAS_NOT_ALLOCATED
libhttp.dylib      HttpContextFree(HttpContext*) + 512
al                 lang::vm::VM::CallNative(...) + 496
al                 lang::vm::VM::CallNativeKw(...)
al                 lang::vm::VM::InstCallMethodKw(long)
```

脚本在第一步（带关键字参数的 `http.get`）就中止了，没有输出。

之后的尝试都没有复现，全部以正常的 `ConnectionRefusedError` 结束：

| 尝试 | 次数 | 结果 |
|---|---|---|
| 没有服务进程，直接请求 | 当前代码与修复之前的代码各 40 次，另有 25 次 | 没有中止 |
| 服务进程与请求同时启动 | 12 次 | 没有中止 |
| 接受连接后立即关闭的服务进程 | 25 次 | 没有中止 |
| 先大量分配并丢弃字符串，再请求 | 3 次运行，每次 600 个请求 | 没有中止 |

## 影响

请求无法建立连接时进入这条错误路径，例如目标服务尚未启动或已经退出。出现时的后果是进程中止，而不是抛出连接错误。

## 根因方向

`HttpContextFree` 释放请求上下文里的若干指针。中止信息说明其中至少一个指针当时不是由 malloc 返回的值。最可能的情况是上下文用 `malloc` 分配后，在连接失败的分支上有些字段还没有被赋予有效值就被释放；这种错误取决于这块内存此前的内容，所以只在这个内存块恰好被复用的时候出现。修复前先核对上下文的分配和初始化顺序：改为 `calloc`，或者在分配后立即把全部字段清零，并在释放函数里只释放非空指针。

## 复现

没有稳定的复现步骤。最接近当时条件的做法是：用 release 构建，在一个临时端口上启动 `tests/SPEC/support/delay_server.al`，在它开始监听之前运行一个向同一端口发起带关键字参数的 `http.get` 的脚本，重复多次。中止时的退出码是 134，标准错误里有 `POINTER_BEING_FREED_WAS_NOT_ALLOCATED`。

## 2026-12-20 开发方取证更新

单内修复方向的前提（"上下文以 malloc 分配、失败分支字段未清"）与树内实现不符：
`HttpContextNew`（`modules/http/http_context.cc:8`）自引入即以 `calloc(1, sizeof(HttpContext))`
分配，`HttpContextFree` 的各指针释放均带非空判空——分配/清零前提不成立。单次
SIGABRT 的 `HttpContextFree+512` 面（"pointer being freed was not allocated"）需要
新的归因方向（候选：字段在生命周期中途被换入非 malloc 指针、或与 libhv 内部
`HttpContext` 结构定义的跨边界字段混淆）；约 1800 次连接失败复现零命中。本单维持
open，需要再现窗口（首次观测的负载形态）或下一下探方向后再动。
