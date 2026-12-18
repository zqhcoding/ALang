# Issue #516: [GC/中] TSan 构建下 mem_suite 半数用例 SIGSEGV（无竞争报告，单跑不复现）

- **分类**: 语言运行时（GC / 内存套件在 TSan 构建下的稳定性；诊断采集缺口）。
- **风险**: 中。TSan 是并发缺陷的验收工具，套件在该构建下半数用例崩溃使验收不可用；崩溃是否源于
  真实竞争目前无法判定。
- **日期**: 2026-12-18
- **状态**: open（现象实测，未分诊）

## 现象（实测）

macOS arm64，`bash build.sh -T`（按 `docs/agents/tsan.md` 的本地门补丁 + Apple clang 21 的 arm64 TSan
运行时）。`bash tests/gc/mem_suite/run.sh`（TSAN_OPTIONS=halt_on_error=0）：30 例中 15 例失败——

- 若干 `FAIL_BUDGET`（240s 用例预算超时，TSan 减速所致，属环境性）；
- 6 例 `FAIL_CRASH (return code 139)`：coro_lifecycle、container_observe、closure_capture、
  rc_grow_drop、rc_intrinsic_churn、intern_key_escape；
- **全程零 `WARNING: ThreadSanitizer` 竞争报告**；
- 崩溃前 sysmon 反复报 "GC safepoint unreached -> preempt broadcast"（约 2-5 秒间隔）。

单跑对照：`AL_GC_THRESHOLD=5000 output/bin/al tests/gc/mem_suite/src/mem_closure_capture.al` 在同一
TSan 二进制下 exit=0 正常结束，无崩溃无报告——崩溃仅在套件 Harness 驱动（多用例连跑 + 采样监控）
下出现，且 Harness 不采集子进程 stderr，崩溃现场信息丢失。

弱引用守卫在同 TSan 二进制下全部通过（callable、resurrect、reflection、jit、coro_iter、weakref、
weak_attr 七个守卫，零竞争报告；reflection 首跑在沉降断言上超时一次，复跑两次通过，属 TSan 减速下
的沉降裕度问题，非竞争）。

## 影响

- TSan 验收（#500/#515 的并发协议复核）在 mem_suite 维度不可用。
- 若崩溃源于真实竞争，现行竞争检测没有覆盖到（无报告即崩溃）。

## 处置方向

1. Harness 采集子进程 stderr 与 TSAN_OPTIONS=handle_segv=1 的 TSan 报告，保留崩溃现场。
2. 单例隔离复跑（Harness 驱动单例 vs 直接驱动），区分 Harness 因素与负载因素。
3. sysmon 的 safepoint 饥饿与崩溃的先后关系需要时间线对照（preempt broadcast 与崩溃点）。
