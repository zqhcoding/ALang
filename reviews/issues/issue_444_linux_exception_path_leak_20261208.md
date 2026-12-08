# 444 — Linux 宿主异常路径内存泄漏（mem_suite exception_churn/exception_rethrow FAIL_LEAK）

分类为 VM 内存管理（泄漏）。风险为高。2026-12-08 登记，状态为 tofix，待开发方定位修复、审计方验收。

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
