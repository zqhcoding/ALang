# Issue #305: [gc/高危] cycle 模式 safepoint 入口 GcCollector::DiagRound 空指针解引用 SIGSEGV：macOS-ASan 与 Linux-release 双平台确定性崩溃（test_gc_module_mode_matrix 六模式轮失败；11-16 全绿后出现的新回归窗口）

- **分类**: 运行时 GC / 诊断轮（DiagRound、safepoint、cycle 收集器三者的交叉）——崩溃
- **风险**: 高。cycle 收集器是生产默认模式。Linux release 实机
  （deepin/gcc，HEAD+cli 修复补丁）5/5 确定性 SIGSEGV；macOS ASan 3/3
  确定性 SIGSEGV（套件主轮与 single-worker 轮 2/2 同签名）；macOS
  release 5/5 存活；full 模式三构建 0/3 全部通过。平台矩阵指向时序敏感的
  null 解引用：macOS release 的时序恰好避开。Linux 门禁的 gc 类目被阻塞，
  Linux 生产 cycle 应用命中同一形态即崩溃。
- **日期**: 2026-11-20。审计轮的 ASan gc 门禁抓获后，又在 Linux 主机实机扩面。
- **状态**: resolved（2026-11-23 确定根因并修复 `ef05461c0`：诊断轮与
  explicit 收敛的轮次位移交互使 DiagRound 以陈旧 op 和 null target 重跑。
  修复内容：kDiag 分支加 DiagStaged 门控、消费时重置 op、无 target 上报时
  不再解引用；mode_matrix 复现从 2/3 SIGSEGV 到 20/20 通过（cycle/full
  双模式），套件内已完成轮次 4/4 PASS。平台矩阵的 Linux 行待实机复验）

## 平台矩阵（实测，HEAD `4f6573c71`）

| 构建面 | cycle 子进程 | full 子进程 |
|---|---|---|
| macOS arm64 release（主树 16:11 二进制） | 0/5 崩（rc=0） | — |
| macOS arm64 ASan（alang-tmp 16:11 二进制） | **3/3 崩（rc=139）** | 0/3 |
| Linux x86-64 release（deepin/gcc 实机） | **5/5 崩（rc=139）** | 0/3 |

- Linux 主机聚焦套件（--only module,fs,coroutine,gc,jit,graph,exception,type_annot）
  三轮：mode_matrix 3/3 轮全部失败（主轮、单 worker、forced-parallel）；
  stress 轮 176/176 通过；
- ASan gc 套件：主轮 71/72、single-worker 轮 71/72，唯一失败项是 mode_matrix。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64）

```bash
# ASan 构建（ASan 树 <checkout-asan> output/bin/al，16:11 干净 HEAD 构建）：
AL_MATRIX_CHILD=run AL_GC_MODE=cycle output/bin/al tests/gc/test_gc_module_mode_matrix.al
# rc=139 SIGSEGV；crash dump 落 alang_crash 目录

# release 构建（主树 16:11 二进制 + worktree 纯净构建）同形态：
# rc=0，MATRIX-OK mode=cycle —— ASan 专属

# ASan gc 套件轮（--only gc）：
# 主轮 71/72 + single-worker 轮 71/72，唯一红 = test_gc_module_mode_matrix（确定性）
```

## 崩溃签名（直接从 crash dump 提取）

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

- 故障点：`DiagRound+0x14cc` 处对空指针做 atomic load。诊断轮枚举
  某登记表/链时读到 null 头结点，且没有防护；
- 触发路径：safepoint 入口（MnEnterSafepointIfRequested）内嵌 lambda
  直接驱动 DiagRound，诊断轮跑在 VM 主线程的 safepoint 窗口里；
- 与 #290 的残余开放问题同域（freed-but-linked 节点，以及弱容器 key
  referent 的 pin 记账延迟）：ASan 毒化语义把已释放槽位的字段读变
  null 或封毒值，诊断游走因此碰到未设防的空头结点。

## 回归窗口

2026-11-16 审计方审计：`--only gc` 六模式轮 71-72/72 ×5 全部通过，唯一失败项是
rc_audit committed expected-red。2026-11-20：mode_matrix 确定性失败并
SIGSEGV。窗口内 GC 相关提交：`a984bfe4a`（runtime narrow-only quota and
budget tuning——heap quota 触碰 GC 分配与安全点的记账）、`1ae007ce8`
（ALANG_NO_COLLECTORS 编译模式，影响收集器构造）、`7f3c9a7a1`（ASan
打包单一化，与 GC 无关，低嫌疑）。候选开发方 bisect 起点为 a984bfe4a。

## 根因（2026-11-23 定案，bisect 免除）

不是候选提交的字段损坏，而是诊断轮与 explicit 收敛的调度交互：

1. `gc.collect("full"/"cycle")` 启动 explicit 收敛（gcExplicit_=true），
   收敛中途 `gc.retainers/snapshot/diff`（mode_matrix 测试 :110/:117/:120
   正是这种交错）把轮类位移为 kDiag。RequestDiagRound 只改 kind，不清
   gcExplicit_；
2. safepoint 无条件执行 DiagRound（消费 diagOp_/diagTarget_，但不重置
   diagOp_）；其 drain 步骤可能 free（progressed=true）；
3. 收敛收尾按陈旧的 kind=kDiag 重新拉起 barrier，下一轮 DiagRound 以
   陈旧的 op=kRetainers 且 diagTarget_=null 重跑，
   `target->refcount.load()` 原子加载落 0x0。ASan 不插桩原子操作，所以直接
   SIGSEGV；release 的时序常避开第二步的 progressed 窗口，因此
   release 存活、ASan 确定性复现。

## 修复（ef05461c0）

- runCollection 的 kDiag 分支加 `DiagStaged()` 门控：无暂存请求的
  重拉轮不执行（读作零进度轮 → 位移收敛干净终止）；
- DiagRound 消费请求时重置 diagOp_（杜绝陈旧 op 复用）；
- kRetainers/kAuditObject 对 null target 上报 error 不复引用
  （报告走既有 {op, error} 形态）。

## 复验

- 复现命令修复前 2/3 rc=139，修复后 20/20 rc=0（cycle/full 双模式）；
- gc Full-Forensics 套件轮：mode_matrix 已完成 4 轮全部通过（套件其余
  FAIL 为该轮已知预算超时家族，与本单无关）；
- DIAG_TRACE 区段标记（AL_DIAG_TRACE）留作后续诊断工具。

## 复现命令

```bash
# ASan 构建（HEAD 4f6573c71）：
AL_MATRIX_CHILD=run AL_GC_MODE=cycle output/bin/al tests/gc/test_gc_module_mode_matrix.al   # rc=139
bash tests/run.sh --only gc --fresh                                                          # 六模式轮确定性红
```

## 复现测试用例

`tests/gc/test_gc_module_mode_matrix.al`（既有守卫即可复现，无需新建复现文件；
守卫本体按 #292 家族处理，不改动）。

## SPEC 引用

SPEC §24.4（GC 模式与诊断环境变量）；§22.5（GC 收集器不变量）。

## 源码证据

`lang/c/vm/gc_diag.cc`（DiagRound 游走站点，+0x14cc 对应点待开发方行级
定位）；`lang/c/vm/vm.cc` MnEnterSafepointIfRequested 内嵌诊断驱动点。
