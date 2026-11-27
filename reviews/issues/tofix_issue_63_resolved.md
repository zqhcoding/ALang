# tofix Issue #63 resolved: 泄漏门禁失败类的收尾（九类问题加一个 harness 缺口，开发方按调用栈逐一定位并全部修复）

- **修复**: 2026-09-15（分五个提交：MakeString 跟踪 / MakeBytes+re+http / fs+http 注册表与 join / 覆盖孤儿 / errorType 字面量；harness 预载缺口单列）
- **对应 issue**: `issue_63_makestring_makebytes_orphan_leak_20260915.md`
- **状态**: resolved（2026-09-16 审计方验收通过）

## 修复内容（按类）

| # | 类 | 根因 | 修复 | 文件 |
|---|---|---|---|---|
| 1 | ThrowTypedErrorEx 字符串扩展属性 strdup | `FromStr(std::string)` 按值拷贝无释放 | Make* 登记调用范围跟踪集合，`CleanupUnconsumedArgs` 三退出路径统一释放 | `lang/c/vm/module_api.cc` |
| 2 | ApiMakeBytes 缓冲孤儿 | 同上（bytes 缓冲未登记） | 同上 + 转换/参数清理路径补 erase | 同上 |
| 3 | pcre2_code 异常路径跳 free | `DoSubstitute` 抛 RegexRuntimeError 跳过调用点 free | RAII `Pcre2CodeGuard`（ReSub/ReSubN/RegexObj.sub） | `modules/re/re_adapter.cc` |
| 4 | http marshal 退出竞态 | post 后未消费即退出 | 未消费 marshal 注册表 + 命名空间 `__finalize` 扫除 | `modules/http/http_hv.cc/.h`、`http_module.cc` |
| 5 | fs 异步上下文孤儿 | CoroUnblock 解包后恢复处理器未及执行 / worker 仍飞行 | 活上下文注册表 + `FsAsyncShutdownSweep` | `modules/fs/fs_context.cc/.h`、`fs_module.cc` |
| 6 | http in-flight worker 退出 | detached worker 失败分类期间退出 | worker 句柄注册表，`HttpHvDoAsync` 去 detach，扫除时先 join（libhv 超时上界保证有界） | `modules/http/http_hv.cc` |
| 7 | fs RecordOpenFailure 覆盖孤儿 | dispatch 已 strdup 进 `ac->origPath`，失败记录又把同一个指针 strdup 一遍覆盖该字段，第一份成为孤儿（每次失败的打开产生 1 块） | 先做局部拷贝，再 free 字段，最后重新赋值 | `modules/fs/fs_adapter.cc` |
| 8 | http errHost 拷贝孤儿 | worker strdup 进 `result->errHost`，adapter 的错误路径又 strdup 一份拷贝并把字段置空，原来那块成为孤儿 | 直接接管指针（`ctx->errHost = result->errHost`） | `modules/http/http_adapter.cc` |
| 9 | fs errorType strdup 字面量 | readBytes worker 把静态字面量 strdup 进 `errorType`（其余站点都是字面量直接赋值，并且 free 不含该字段） | 改为字面量直接赋值 | `modules/fs/fs_adapter.cc` |
| 10 | harness：ASan 链接的 UT 启动就退出 | UT 传递依赖 ASan 模块库（libhv.so）时，loader 把 libasan 排在 libstdc++ 之后，启动即 abort（rc=1），因此每轮 Linux ASan 门禁都会失败 | 每个 UT 先用 `ldd` 检测，链接了 ASan 的预载运行时；非 ASan 的 UT 不预载（避免误开泄漏判定） | `tests/run.sh` |

已经确认可以接受的泄漏（记录在案，不算缺口）：fs 阻塞队列的 worker（FIFO 可能永久等待，无法 join）与 http 中 join 之后才完成的 post，这两处的泄漏被保留，理由与 dlopen 句柄不释放相同。

## 开发方验证记录

- macOS（Apple M4，release）：全量 `bash tests/run.sh` 结果 845/845，SPEC 357/357，0 失败；跑了多轮，包括每一步修复之后。fs、http、re、exception、error 分类单独复跑全部通过。
- Windows（WSA 路径，MSVC release）：全量构建，re、http、socket、fs、exception、coroutine 六个分类 0 失败。
- **Linux**（Deepin 8C，ASan+LSan 权威门禁，上游 `baeaafc9` 树 + 全修复）：
  - 泄漏命中 0（修复前逐轮由 16 减到 14、13，最后递减至 0）；
  - 主套件 842/845，只剩 3 项：`http/test_http_post_streaming_large`（既有网络抖动）、`gc/test_gc_bigstring_container_churn`（既有负载敏感），这两项单独复跑都能通过；`ut/http_serve`（#10 的 harness 缺口，修复后直接运行 UT_RC=0）；
  - SPEC 357/357 PASS；
  - mem_suite 在上游 `baeaafc9` 下于 ASan 构建整体跳过（RSS 判定无效），显示 SKIP。
  - 最终确认轮（gate11）：泄漏命中 0；主套件 843/845（只剩上述 2 项既有抖动）；SPEC 357/357；ut/http_serve 通过，harness 预载修复生效。

## 审计方验收（2026-09-16）

1. 代码审核通过（五个修复加两处 harness 改动）：
   - VM 侧机械修复（类 1/2）：MakeString 与 MakeBytes 的堆副本全部登记进
     `s_langSlotOwnedStrings`。转换路径（STRING :233、BYTES :242、dict-list 容器元素
     :655-744）做 erase 加 free；`FreeLangSlotString` 先 erase 再 free；
     `CleanupUnconsumedArgs` 的扫除带 `s_freedLangResources` 以防止双重释放。
     CoroBlock 的挂起路径（:13504/:13508）叠加核对之后确认没有双重释放的窗口。
     throw 的豁口由 vm.cc:13489 在 `catch(...)` 内先扫除再 rethrow 覆盖，
     这是 SPEC §21.6 规则 7 的实现收尾。
   - re（类 3）：`Pcre2CodeGuard` RAII 覆盖三个站点，异常路径和正常路径都 free，
     所有权转移没有歧义。
   - http/fs 注册表（类 4/5/6）：marshal 回调先注销再消费。fs 由
     `FsAsyncContextFree` 单点释放（注销时取址）。http worker 去掉 detach 改为 join
     （libhv 的超时上界保证 join 有界），扫除时先 join 再扫 marshal，这个顺序排除了
     在飞竞态。两处「sweep 之后完成仍然泄漏」的情况记录为已经接受的行为。
   - 所有权修正（类 7/8/9）：`RecordOpenFailure` 改为先局部拷贝、再 free、最后重新赋值；
     `HttpOnResponse` 直接接管指针并置空源字段；errorType 改为字面量直接赋值。
     三处都消除了孤儿对象，也没有引入双重释放。
   - harness（#10）：用 `ldd` 检测，nm 看不到传递依赖，这个历史缺陷已经修复；
     再按每个 UT 预载运行时。非 ASan 的 UT 不预载，行为完全不变。
2. 远端 Linux 权威门禁独立复跑（s5v6 = `392fde81`，ASan Debug 构建，2026-09-16）：
   泄漏门禁开启，全量日志的 Sanitizer ERROR 命中 0；主套件 843/845（只剩 2 项既有抖动，
   单独复跑都是 rc=0 且 0 泄漏）；SPEC 357/357 PASS；ut/http_serve 通过；
   mem_suite 按上游设计 SKIP。结果与开发方 gate11 的记录完全一致。
3. 本地 macOS release：全量 845/845，SPEC 357/357，0 失败（与开发方记录一致）。
4. 构建自检步（apy 安装）在 ASan 构建下报告的 7 处 14396B 泄漏，逐栈核实为
   conda CPython 3.11 解释器自身的分配（`_PyMem_RawMalloc`），不属于 ALang。
   门禁不覆盖构建这一步，情况记录在案。
5. 回归保护判定：#63 的回归保护就是泄漏门禁本身（Linux ASan 下默认开启判定、没有豁免）。
   九类问题的触发路径都由既有的错误路径测试和竞态测试覆盖，每轮门禁自动检验。
6. 修复提交：`1d72f0af`、`feb65c91`、`17486d4f`、`6e17c3e3`、`34d623a4` + harness `bcc1983b`、`d01d4a76`。
