# 444 — Linux 宿主异常路径内存泄漏（mem_suite exception_churn/exception_rethrow FAIL_LEAK）

分类为 VM 内存管理（泄漏）。风险为高。2026-12-08 登记，状态为 resolved（2026-12-10 修复并完成 Linux、macOS、Windows 验证）。

## 观测行为（实测）

Linux 主机（Deepin 23，GCC 12.3.0，Release LTO 构建）上全量套件的 mem_suite 两个异常类工作负载判 FAIL_LEAK：

```text
[exception_churn]    ✗ FAIL_LEAK  (Memory growing steadily: 3.91 -> 10.18kB/sample
                                  (not stabilizing, 28390kB not released), samples=3562)
[exception_rethrow]  ✗ FAIL_LEAK  (Memory growing steadily: 11.57 -> 11.37kB/sample
                                  (not stabilizing, 20480kB not released), samples=3198)
```

同一提交在 macOS（arm64，Release）上直接运行 `mem_exception_churn.al` 三次，峰值足迹完全平稳
（71877064 / 71811528 / 71860680 字节，波动小于 0.1%），无泄漏迹象。同一工作负载两平台行为
相反，判定为 Linux 独有的异常路径持留。

## 工作负载与量级核对

`tests/gc/mem_suite/src/mem_exception_churn.al`：循环 300000 次 try/catch，依次抛出 str、dict、
类实例；每次 throw 构造一个 `GcNew<ExceptionInfo>` 并挂接被抛值，catch 后两者应可回收。
28390kB 的未释放量与 300000 次 × 约 100 字节的 ExceptionInfo 尺寸量级吻合，倾向于真实的
对象持留而非 glibc malloc 竞态噪声。`exception_rethrow.al` 为嵌套重抛变体，同样增长。

## 影响面

异常高频使用的长驻进程（事件循环、重试逻辑）在 Linux 上会随抛出次数线性吃内存，最终
触发 `--max-heap` 或系统 OOM。两台 Linux 验证机与下游 Linux 部署都受影响。

## 根因方向

按 `docs/agents/memory-debugging.md` 的顺序定位：先开 rcAudit 对照 Linux/macOS 的
ExceptionInfo 分配-回收计数，再看 canary/REFREC 输出确认是 ExceptionInfo 本体、被抛值还是
两者被 native 侧持留。注意 Linux 专属分支：`std::exception_ptr` 的使用点、信号栈与
backtrace 捕获路径、以及 LTO 构建差异。引入时间未知：拉入的 2326 个提交跨度内 Linux 从未
跑过该套件版本，无更早基线可比。

## 复现命令

```sh
bash tests/gc/mem_suite/run.sh            # 全量（约 6 分钟）
# 或单负载观察 RSS：
timeout 120 output/bin/al tests/gc/mem_suite/src/mem_exception_churn.al
timeout 120 output/bin/al tests/gc/mem_suite/src/mem_gc_exception_rethrow.al
```

独立守卫用例 `tests/gc/test_gc_exception_churn_leak.al`：两轮各 2000 次 throw/catch
（str/dict），每轮后 `gc.collect("full")`，断言 `gc.stats()` 的 exceptionInfo 与 live 桶
跨轮不增长，并打印两轮快照与 mallocLive 作诊断输出。macOS arm64 当前绿（三轮确定性通过）；
泄漏宿主上该守卫按本轮证词预期转红，随修复转绿。

## 验收

mem_suite 在 Linux 主机上 `exception_churn` 与 `exception_rethrow` 判 PASS（增长斜率回落到
监控阈值内），全量套件主轮的 `gc/mem_suite` 不再出现在失败清单；守卫
`tests/gc/test_gc_exception_churn_leak.al` 在 Linux 上转绿，且 macOS 侧无回归。

## 证据收窄（2026-12-09 会话，Linux 主机实测）

- **GC 堆排除**：异常 churn 全程 `AL_GC_LEAKCANARY=1` 出口普查 `leak=0 components=0`（GC 可见对象零滞留）；mem_suite JSON 的 SLABTREND 显示每桶 alloc/free 全程平衡（b0: alloc=396633 free=396633；b1 差值 1254 = SLABLIVE 出口存活 1266，精确对账），且 **[GCPAGES] 各桶页数全程恒定**（b64=3 b96=2 b128=8 b384=15…）——GC slab 不增长，滞留不在 GC 堆也不在 slab 池。
- **分配器排除**：`MALLOC_ARENA_MAX=1` 下整套 mem_suite 重跑，`exception_churn` 仍 FAIL_LEAK（10.657kB/sample，28186kB not released）——纯 glibc arena 保留假设不成立。
- **形态**：增长**加速**（first_half_slope 4.06 → second_half_slope 10.66kB/sample）——指向按投掷次数累积的容器/表类结构或每次投掷的分配链在某处漏登回收，而非恒定斜率的 slab 保留。
- **结论**：投掷路径上存在 ~90B/次量级的**非 GC malloc 泄漏**（~90B × 300k ≈ 28MB 与实测吻合）。rcAudit/canary 只追踪 GC 引用、无法命中；下一步定位工具 = Linux 主机 valgrind memcheck/massif 跑 churn 负载取泄漏分配栈（非 GC malloc 的调用点），候选面：异常对象链（ExceptionInfo 的非 GC 伴随分配）、诊断串、__cxa 异常池外伴随结构。

## 根因与修复（2026-12-10）

Linux Debug 构建的 Valgrind Memcheck 将泄漏栈精确定位到 `Exception::Exception` 在 `exceptions.h:96` 的 `message_` 字符串拷贝，调用点为 `VM::InstThrow` 的 `control.cc:690`。3 次长消息投掷产生 2 个 definitely lost 缓冲区，最后一个缓冲区由传输记录持有。

快速传输路径使用 libstdc++ 的 `std::string` 移动赋值时，`always_equal` 分配器会交换目标和源的堆缓冲区。旧的传输记录缓冲区因此转移到局部 `Exception`，随后 `longjmp` 跳过局部析构，形成每次投掷约 30 字节的泄漏。C++ 异常传输路径没有该问题，macOS libc++ 路径也没有该行为。

修复提交 `00c657250` 在暂存新异常前用作用域内的空 `Exception` 与传输记录交换。交换伙伴在跳转前析构并释放旧缓冲区，新的异常随后直接进入空的传输记录。该改动保留了异常值和元数据语义。

## 修复验证

- Linux Valgrind：3 次投掷从 63 bytes / 2 blocks definitely lost 降为 0 bytes / 0 blocks。
- Linux Valgrind：约 140000 次投掷从 4,138,603 bytes / 139,939 blocks definitely lost 降为 40 bytes / 1 block。剩余 40 bytes 来自 `VM::InstDefineClass` 的一次性类元数据分配，不在异常投掷栈内。
- Linux mem_suite：`exception_churn` 与 `exception_rethrow` 均为 PASS。
- Linux 守卫：`tests/gc/test_gc_exception_churn_leak.al` 转绿。
- macOS：异常 churn 守卫和 `mem_exception_churn.al` 通过。
- Windows：修复后的构建完成 gc、coroutine、functions 聚焦套件四轮验证，330/330、330/330、330/330、185/185 全部通过。

本单验收完成。GC stress 下个别测试的性能预算边际问题在修复前后 A/B 中均复现，与本单异常缓冲区泄漏无关。
