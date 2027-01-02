# 审计报告（2027-01-02）：问题单修复验收 + 新缺陷挖掘

## 元信息

- **审计对象**：`origin/master` 提交 `4a01c033d` 上的全部待验收问题单（46 张带修复单的 tofix 单，另有 #512、#575、#581 三张
  只有发现单的数字单）、12-30 审计基线 `8bbf8df53` 之后的 28 个实现提交、新缺陷挖掘。
- **审计基线**：`4a01c033d`。三台构建主机先拉取到该提交并增量构建，再开始验收；修复前对照使用基线 `8bbf8df53` 的
  `lang/`、`modules/`、`py/`。
- **方法**：逐张核对发现单的验收标准、修复提交与守卫；带守卫的单在 macOS arm64 上做修复前后的对照运行，平台专属单在对应的
  构建主机上对照；三台主机各跑一轮全量套件并从运行记录里逐个提取全部问题单守卫的判定；内存安全类守卫在 Linux x86_64 的
  ASan 与 ThreadSanitizer 构建上复跑。新缺陷只对审计方实际运行并完整读过输出的现象立案，每张单配一个仓库内守卫并经
  `tests/run.sh --test` 确认判负。
- **验证平台**：macOS arm64（release 与 ASan 两构建）；Linux x86_64 构建主机（release、ASan、ThreadSanitizer，后两者在
  `4a01c033` 的独立工作树上构建）；Windows x64 构建主机（release）。
- **裁决与纪律**：审计方不改 ALang 实现代码；本轮对 `lang/`、`modules/`、`py/` 没有任何改动。

## 1. 验收轮结论

待验收 48 张：42 张转 resolved，其中 40 张验收通过、2 张以 non-issue 确认；3 张只有发现单的数字单验收通过；3 张验收不通过
维持 tofix。各单的证据写在对应修复单（或发现单）末尾的"审计方验收记录（2027-01-02）"一节。

### 1.1 验收通过（40 张，修复单改名 `_resolved`，发现单状态行与台账行同步）

- 12-30 验收不通过后补齐 SPEC 或残留修复的单：#293、#403、#442、#487、#534、#549、#573、#574、#524。SPEC 阻塞项在两种语言
  的 SPEC 中都已落实；#573、#574、#403 的守卫在基线构建 `8bbf8df53` 上判负、当前构建通过。
- 12-30 本轮没能完成验收的单：#178（四项 Windows 专属用例已在 Windows x64 构建主机逐项复跑）、#494（六个用例在 Linux ASan
  构建上以退出码 1 被拒绝且没有 sanitizer 报告）。
- 12-30 之后开发方修复完成的单：#218、#431、#545、#583、#584、#585、#586、#588、#589、#590、#591、#592、#594、#596、#597、
  #595、#598、#599、#600、#602、#603、#605、#606、#607、#608、#609、#610、#613、#614。其中 #585、#586、#588、#589、#590、#591、
  #592、#599、#614 在 macOS arm64 上有修复前后对照，#594、#602 在 Windows x64 构建主机上有修复前后对照，#609 在 Linux
  ThreadSanitizer 构建上有修复前后对照。
- 只有发现单的数字单：#512、#575、#581，验收记录写入发现单。

### 1.2 non-issue 确认（2 张，修复单改名 `_resolved`）

- #593：立案前提不成立。#593 立案时基线分支写出的策略字符串有两个左花括号、一个右花括号，JSON 解析器拒绝它是正确行为。
  审计方在 Linux x86_64 构建主机上核对了该分支写出的文档。
- #612：立案前提不成立。`SPEC_zh.md` 第 2978 行（§7.2）规定构造对象时不调用任何方法，第 3035 行（§7.2.3）规定初始化器按
  声明顺序绑定位置参数。

### 1.3 验收不通过（3 张，维持 tofix）

- #587：多赋值目标的直接字面量形态已修复，匿名函数字面量被三目条件或短路运算包裹时仍然绕过持有者名登记，另立 #617。
- #601：大响应的流式 `http.post` 已完整，同一协程连续调用时仍出现正文截短、崩溃与 `std::bad_alloc`，另立 #618。
- #604：原缺陷已消除，修复提交 `cd5b28841` 引入回归（带两个属性的错误经 `array.apply` 回调抛出时丢失属性），另立 #615。

## 2. 新缺陷（#615–#619，5 单，守卫全部入库）

| # | 风险 | 摘要 | 守卫（修复前判负） |
|---|---|---|---|
| 615 | 中 | `ApiPendingError` 把属性名复制进 `std::vector<std::string>` 并在每次加入后保存 `back().c_str()`；错误带两个属性时第二次加入触发扩容，第一个名字的指针失效。门控运行中经 `array.apply` 回调抛出的 `CapabilityError` 丢失 `.resource`。macOS ASan 报 heap-use-after-free。由 `cd5b28841` 引入 | `tests/array/test_array_apply_callback_capability_attrs.al` |
| 616 | 低中 | `isinstance` 对类对象参数按类名比较，两个模块各有一个同名类时跨模块返回 true。由 `917baeb2d` 保留的既有行为 | `tests/class/test_class_isinstance_cross_module_same_name.al` |
| 617 | 中 | 匿名函数字面量被三目条件或短路运算包裹时不登记持有者名，四种形态每次创建滞留约 125 字节，`gc.collect` 不回收 | `tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al` |
| 618 | 高 | 同一协程连续发起带 `chunkCb` 的 `http.post`，数百次后进程以 SIGSEGV 或 SIGBUS 结束（`HttpPost` → `HttpMakeResponseObject` → `HttpUtf8Sanitize`），或抛出 `std::bad_alloc`，或正文截短 663 字节。macOS 上 1000 次迭代的运行 6 次中 5 次失败 | `tests/http/test_http_post_streaming_back_to_back.al` |
| 619 | 中 | 类值作为原生调用的参数时，`RegisterScopeHandout` 与 `ReleaseHandoutResource` 的类型分支没有类值，每次调用泄漏一个 104 字节的函数引用并永久保留类可调用对象。由 `079d9772e` 引入 | `tests/native_module/test_native_module_class_arg_leak_free.al` |

#619 的来源：验收 #604 时，其守卫 `test_api_probe_call_throw_retain.al` 在 Linux ASan 构建下用例自身通过、进程退出时
LeakSanitizer 报告一个 104 字节的直接泄漏。审计方用 2000 次循环的探针确认每次调用泄漏一个对象（200000 字节、2000 个
对象），在 macOS release 构建上每 50000 次调用常驻内存增长约 5.5 MB。该泄漏不在 #604 的修复范围内。

#617 的来源：验收 #587 时，审计方把多赋值目标守卫的形态推广到条件与短路运算的分支上，四种形态都滞留。

#618 与 Linux 套件里的崩溃：Linux 强制并行轮里 `test_http_post_streaming_stale_wake_reuse.al` 与
`test_http_put_delete_patch.al` 在 25 秒内留下 4 份 SIGSEGV 转储，崩溃点都是 `SlabAllocator::Alloc` ← `GcNew<HeapFrame>`分别来自
libhttp 回调里的 `ApiSpawn` 与 `InstCo` 的 `SpawnCoroFromStack`，故障地址是堆帧指针右移 8 位或 16 位后的值。同一现象在 macOS 上
的表现是 #618 的崩溃与截短；两者是否同源尚未证明，单独复跑两个用例 300 次没有再现。详见 #618。

## 3. 新缺陷挖掘的覆盖面与未做项

- 代码审读覆盖 `8bbf8df53` 之后的全部 28 个实现提交，包括三个性能提交（`f8a216fa6`、`917baeb2d`、`2c6f151d5`）。`917baeb2d`
  的 `isinstance` 名字匹配产生 #616；JIT 字符串相等在解释器与 `-j` 两种模式下的差分结果一致。
- `lang/c/compiler/pass/bytecode_passes.cc` 的融合逐个核对：`CallMethodImmFusionPass` 的分支目标检查由 #614 补上；
  `LoadLocalStoreAttrImmFusionPass` 由操作数顺序保证安全；`TypeSpecializeBinaryPass` 用混合类型的三目表达式探针没有发现
  错误编译。
- 字节码缓存：编译器源指纹使修复前的缓存在修复后失效，已用 `(c ? a : b).Add(10)` 验证。
- 没有做的项：Linux ASan 构建上的崩溃追捕没有收获。`test_http_post_streaming_stale_wake_reuse.al` 在 Linux ASan 构建下每次
  运行都超过 120 秒被超时终止，追捕循环在 #618 的修复方向明确后不再需要。

## 4. 平台验证

三台主机各在 `4a01c033d` 上跑一轮全量套件。Linux 与 Windows 的树上没有审计方的新守卫；macOS 的树上在套件运行中途加入了
#615 与 #616 的守卫，这两张单的守卫在 macOS 的判定是判负。

| 平台 | SPEC | 主轮 | 单 worker | 强制并行 | 压力 | GC 四轮 |
|---|---|---|---|---|---|---|
| macOS arm64 | 476/476（两轮） | 1819/1819 | 1781/1783 | 1780/1782 | 345/345 | 95/95 ×4 |
| Linux x86_64 | 476/476 | 1818/1818 | 1781/1781 | 1780/1781 | 345/345 | 95/95 ×4 |
| Windows x64 | 476/476（三轮） | 1815/1815 | 1780/1780 | 1780/1779 | 344/344 | 95/95 ×4 |

- macOS：单 worker 轮与强制并行轮里判负的 2 个用例是 #615 与 #616 的守卫（共 4 次判负）。#617、#618、#619 的守卫在套件
  跑过对应类目之后才写入，各自经 `tests/run.sh --test` 单独确认判负。
- Linux：强制并行轮判负 1 个用例。`test_http_put_delete_patch.al` 首次运行失败，重试以 `object[CRASH]` 结束；
  `test_http_post_streaming_stale_wake_reuse.al` 首次运行失败后重试通过。转储见 §2。
- Windows：首轮主轮 `ut/conpty` 超过 60 秒预算，续跑时通过；续跑的强制并行轮 `tests/sys/test_sfx_app_tag.al` 判负 1 次
  （断言 `packed artifact must see AL_APP_DIR at the extraction root`），同一主机直接运行 5 次全部通过。
- Windows 在 16:03 被计划任务再次触发了一轮全量套件（见 §5 第 2 项），当时主机上还有另一个项目的作业在运行：SPEC 476/476
  （三轮）、主轮 1814/1815、单 worker 1778/1780、强制并行 1780/1780、压力 344/344。判负的 3 次都是预算超时，见 §5 第 1 项。
- 全部问题单守卫在三台主机的每一轮运行里都通过，唯一例外是上面的 `test_sfx_app_tag.al` 与预算超时的两个用例；逐个守卫的判定次数取自各主机的
  运行记录（macOS 3 到 6 轮，Linux 3 到 6 轮，Windows 3 到 5 轮）。

## 5. 观察项

1. Windows 构建主机上受治理子进程的启动变慢，原因未定位。15:57 起 Windows 构建主机上同时运行着另一个项目的作业（它使用主树
   的 `output\bin\al.exe`，其中一个进程持续占用一个核心做纯计算，没有 IO）。16:03 被再次
   触发的全量套件里，`test_safety_sandbox_strict_policy.al` 在主轮与单 worker 轮超过每用例 30 秒预算，
   `test_http_url_scheme.al` 在单 worker 轮打印 `passed` 之后超时，运行器把它们终止并记为退出码 -1（`tests/run.ps1` 第 593 行）。
   审计方的直接测量：同一主机上普通的 `al.exe` 运行只需 25 毫秒；以 `--sandbox-os=<有效策略>` 启动
   `tests/safety/sandbox_strict_child.al` 时，启动器在创建子进程之前阻塞 12 秒到 52 秒以上（进程 CPU 时间 0.12 秒，期间没有
   子进程），三次运行都在 60 秒内没有结束。启动器在创建子进程之前执行的是应用容器配置的创建、路径访问授权与完整性标签
   （`lang/cli/sandbox_win.cc`）。主机只运行套件时（13:03 首轮与 14:53 续跑）这个守卫在预算内通过。两个现象在时间上与另一个
   作业的启动重合，但该作业没有 IO，不能解释阻塞；需要在主机空闲时做受控对照，本报告不立单。
2. Windows 脱离会话的作业启动方式。审计方用计划任务启动脱离 ssh 会话的套件运行，任务带一个"当前时间加 3 小时"的一次性
   触发器，13:03 注册的任务在 16:03 被再次触发，重跑了一轮全量套件并覆盖了首轮的运行记录；首轮的最终判定保存在续跑的
   运行记录里。两个计划任务已删除。后续使用这种方式时，启动后应立即删除任务。
3. `ut/conpty` 单元测试在 Windows 首轮超过 60 秒预算，续跑时通过。
4. `tests/sys/test_sfx_app_tag.al` 在 Windows 续跑的强制并行轮判负 1 次，三轮里通过两轮，直接运行 5 次通过。
5. #587 的守卫原先要求各轮常驻内存完全相等，在 `AL_GC_MODE=cycle` 下 6 次运行中 3 次误判；审计方把判据改为预热后轮间增长
   不超过 512 KB。
6. SPEC 没有写明"未捕获的失败导入撤销模块体的退出处理器"这条规则（#589 的修复行为），由开发方在 SPEC 中定论。
7. eval 中定义的类与常驻类同名时的归属没有文档约定（`RegisterResidentClasses`），由开发方定论。
8. 流式 `http.post` 的 `PostCallback` 在唤醒堆积时连续写入 `write(postPipe) error (errno=35)`，与 #618 里怀疑的机制相关：上一次调用遗留的唤醒把协程恢复到下一次调用里。
9. 仓库里还有 308 处历史的 `(void)` 强制转换，没有逐处核对；#487 修复单要求的那一处已移除。
10. Linux 构建主机的主树在审计结束时仍有一个后台脚本在运行：它用 ASan 构建追捕崩溃，之后做 ThreadSanitizer 的修复前后
    对照并恢复 release 构建。脚本结束前主树的 `output/bin/al` 不是 release 构建，期间不要在该树上拉取或构建。
