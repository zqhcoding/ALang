# Issue #305 — [gc/高危] cycle 模式 safepoint 入口 GcCollector::DiagRound 空指针解引用 SIGSEGV：macOS-ASan 与 Linux-release 双面确定性崩（test_gc_module_mode_matrix 六模式轮红；11-16 全绿后新回归窗口）

- **分类**: 运行时 GC / 取证诊断（DiagRound × safepoint × cycle 收集器）——崩溃
- **风险**: **高**——cycle 收集器是生产默认模式；Linux release 实机
  （deepin/gcc，HEAD+cli 修复补丁）5/5 确定性 SIGSEGV、macOS ASan 3/3
  确定性 SIGSEGV（套件主轮 + single-worker 轮 2/2 同签名）；macOS
  release 5/5 存活、full 模式三构建 0/3 全绿。平台矩阵指向时序敏感的
  null 解引用（macOS release 时序侥幸避开）。Linux 门禁 gc 类目被阻塞，
  Linux 生产 cycle 应用命中同形态即崩。
- **日期**: 2026-11-20（蓝军审计轮 ASan gc 门禁抓获后于 dp 实机扩面）
- **状态**: open（回归窗口 11-16..11-20；候选批次 a984bfe4a/1ae007ce8；
  修复方向附后）

## 平台矩阵（实测，HEAD `4f6573c71`）

| 构建面 | cycle 子进程 | full 子进程 |
|---|---|---|
| macOS arm64 release（主树 16:11 二进制） | 0/5 崩（rc=0） | — |
| macOS arm64 ASan（alang-tmp 16:11 二进制） | **3/3 崩（rc=139）** | 0/3 |
| Linux x86-64 release（deepin/gcc 实机） | **5/5 崩（rc=139）** | 0/3 |

- dp 聚焦套件（--only module,fs,coroutine,gc,jit,graph,exception,type_annot）
  三轮：mode_matrix 3/3 轮全红（主轮/单 worker/forced-parallel）；
  stress 轮 176/176 绿；
- ASan gc 套件：主轮 71/72 + single-worker 71/72，唯一红 = mode_matrix。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64）

```bash
# ASan 构建（~/repo/alang-tmp output/bin/al，16:11 干净 HEAD 构建）：
AL_MATRIX_CHILD=run AL_GC_MODE=cycle output/bin/al tests/gc/test_gc_module_mode_matrix.al
# rc=139 SIGSEGV；crash dump 落 alang_crash 目录

# release 构建（主树 16:11 二进制 + worktree 纯净构建）同形态：
# rc=0，MATRIX-OK mode=cycle —— ASan 专属

# ASan gc 套件轮（--only gc）：
# 主轮 71/72 + single-worker 轮 71/72，唯一红 = test_gc_module_mode_matrix（确定性）
```

## 崩溃签名（dump 内联取证）

```text
[ABORT] --- backtrace (13 frames) ---
frame[3/4] __atomic_base<int>::load (inlined ×2)
frame[5]   lang::vm::GcCollector::DiagRound +0x14cc
frame[6]   VM::MnEnterSafepointIfRequested::$_2::operator() +0x4d8
frame[7]   VM::MnEnterSafepointIfRequested +0x934
frame[8]   VM::RunCoroUntilDone (deadline 形态) +0x1bdc
frame[10]  VM::Run +0x21d4
[CRASH] fault addr: 0x0000000000000000
[CRASH] fault pc: 0x0000000104505cc0 (al 文本段内)
env: AL_GC_MODE='cycle'（子进程形态）
```

- 故障点 = `DiagRound+0x14cc` 处对空指针做 atomic load——诊断轮枚举
  某登记表/链时读到 null 头结点未设防；
- 触发路径 = safepoint 入口（MnEnterSafepointIfRequested）内嵌 lambda
  直接驱动 DiagRound——诊断轮跑在 VM 主线程的 safepoint 窗口里；
- 与 #290 残余开放面（freed-but-linked 节点 / 弱容器 key referent 的
  pin-ledger 延迟面）同域：ASan 毒化语义把已释放槽位的字段读变 null/
  封毒，诊断游走未设防空头。

## 回归窗口

2026-11-16 蓝军审计：`--only gc` 六模式轮 71-72/72 ×5 全绿（唯一红 =
rc_audit committed expected-red）。2026-11-20：mode_matrix 确定性红 +
SIGSEGV。窗口内 GC 相关提交：`a984bfe4a`（runtime narrow-only quota and
budget tuning——heap quota 触碰 GC 分配/安全点记账面）、`1ae007ce8`
（ALANG_NO_COLLECTORS 编译模式——收集器构造面）、`7f3c9a7a1`（ASan
打包单一化——与 GC 无关，低嫌疑）。候选红方 bisect 起点 = a984bfe4a。

## 修复方向

1. DiagRound 全部链/表游走点补空头设防（null 头 → 记 corrupt 样本跳过，
   与 #290 的封毒探测同策略）；
2. safepoint 内嵌诊断轮是否该在 ASan/诊断模式下延后到安全窗口收尾——
   诊断职责不应有崩溃能力；
3. 红方 bisect a984bfe4a 前后双测量定案（#292 同款流程）。

## 复现命令

```bash
# ASan 构建（HEAD 4f6573c71）：
AL_MATRIX_CHILD=run AL_GC_MODE=cycle output/bin/al tests/gc/test_gc_module_mode_matrix.al   # rc=139
bash tests/run.sh --only gc --fresh                                                          # 六模式轮确定性红
```

## 复现测试用例

`tests/gc/test_gc_module_mode_matrix.al`（既有守卫即复现，无需新落盘；
守卫本体按 #292 家族处理不改动）。

## SPEC 引用

SPEC §24.4（GC 模式与取证环境变量）；§22.5（GC 收集器不变量）。

## 源码证据

`lang/c/vm/gc_diag.cc`（DiagRound 游走站点，+0x14cc 对应点待红方行级
定位）；`lang/c/vm/vm.cc` MnEnterSafepointIfRequested 内嵌诊断驱动点。
