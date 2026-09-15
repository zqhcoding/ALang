# tofix Issue #63: 泄漏门禁失败类收口（九类 + 一个 harness 缺口，红方逐栈归因全部修复）

- **修复**: 2026-09-15（分五个提交：MakeString 跟踪 / MakeBytes+re+http / fs+http 注册表与 join / 覆盖孤儿 / errorType 字面量；harness 预载缺口单列）
- **对应 issue**: `issue_63_makestring_makebytes_orphan_leak_20260915.md`
- **状态**: tofix（待蓝军验收）

## 修复内容（按类）

| # | 类 | 根因 | 修复 | 文件 |
|---|---|---|---|---|
| 1 | ThrowTypedErrorEx 字符串扩展属性 strdup | `FromStr(std::string)` 按值拷贝无释放 | Make* 登记调用范围跟踪集合，`CleanupUnconsumedArgs` 三退出路径统一释放 | `lang/c/vm/module_api.cc` |
| 2 | ApiMakeBytes 缓冲孤儿 | 同上（bytes 缓冲未登记） | 同上 + 转换/参数清理路径补 erase | 同上 |
| 3 | pcre2_code 异常路径跳 free | `DoSubstitute` 抛 RegexRuntimeError 跳过调用点 free | RAII `Pcre2CodeGuard`（ReSub/ReSubN/RegexObj.sub） | `modules/re/re_adapter.cc` |
| 4 | http marshal 退出竞态 | post 后未消费即退出 | 未消费 marshal 注册表 + 命名空间 `__finalize` 扫除 | `modules/http/http_hv.cc/.h`、`http_module.cc` |
| 5 | fs 异步上下文孤儿 | CoroUnblock 解包后恢复处理器未及执行 / worker 仍飞行 | 活上下文注册表 + `FsAsyncShutdownSweep` | `modules/fs/fs_context.cc/.h`、`fs_module.cc` |
| 6 | http in-flight worker 退出 | detached worker 失败分类期间退出 | worker 句柄注册表，`HttpHvDoAsync` 去 detach，扫除时先 join（libhv 超时上界保证有界） | `modules/http/http_hv.cc` |
| 7 | fs RecordOpenFailure 覆盖孤儿 | dispatch 已 strdup 进 `ac->origPath`，失败记录**再 strdup 同指针覆盖字段**，首份孤儿（每失败打开 1 块） | 局部拷贝 → free 字段 → 重赋值 | `modules/fs/fs_adapter.cc` |
| 8 | http errHost 拷贝孤儿 | worker strdup 进 `result->errHost`，adapter 错误路径 **strdup 拷贝后置空字段**，原块孤儿 | 接管指针（`ctx->errHost = result->errHost`） | `modules/http/http_adapter.cc` |
| 9 | fs errorType strdup 字面量 | readBytes worker 把静态字面量 strdup 进 `errorType`（其余站点皆字面量直赋且 free 不含该字段） | 改为字面量直赋 | `modules/fs/fs_adapter.cc` |
| 10 | harness：ASan 链接 UT 启动即弃 | UT 传递依赖 ASan 模块库（libhv.so）时 loader 将 libasan 排在 libstdc++ 后，启动 abort（rc=1）——每轮 Linux ASan 门禁必红 | 每_UT `ldd` 检测，ASan 链接者预载运行时；非 ASan UT 不预载（防误开泄漏判定） | `tests/run.sh` |

既定接受面（记录在案，非缺口）：fs 阻塞队列 worker（FIFO 可能永久等待，不可 join）与 http join 后才完成的 post，其泄漏保留——同 dlopen 句柄不释放的既定立场。

## 验证记录

- **macOS**（Apple M4，release）：全量 `bash tests/run.sh` **845/845 + SPEC 357/357，0 失败**（多轮，含每步修复后）；fs/http/re/exception/error 分类独立复跑全过。
- **Windows**（WSA 路径，MSVC release）：全量构建 + re/http/socket/fs/exception/coroutine 六分类 **0 失败**。
- **Linux**（Deepin 8C，ASan+LSan 权威门禁，上游 `baeaafc9` 树 + 全修复）：
  - 泄漏命中 **0**（修复前逐轮 16 → 14 → 13 → 递减至 0）；
  - 主套件 **842/845**，仅余 3 项：`http/test_http_post_streaming_large`（既有网络抖动）、`gc/test_gc_bigstring_container_churn`（既有负载敏感）——两者单测独立复跑 PASS；`ut/http_serve`（#10 harness 缺口，修复后直跑 UT_RC=0）；
  - **SPEC 357/357 PASS**；
  - mem_suite 经上游 `baeaafc9` 在 ASan 构建下整体跳过（RSS 判定无效），显示 SKIP。
  - 最终确认轮（gate11）：泄漏命中 **0**；主套件 **843/845**（仅余上述 2 项既有抖动）；SPEC **357/357**；ut/http_serve ✓ PASS（harness 预载修复生效）。
