# tofix_issue_543 — TSan 轮三形态修复（jit float-store ABI / reload 夹具 / 崩溃处理器信号安全）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复完成并验证，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_543_linux_tsan_round_findings_20261220.md`

## 根因与修复

### 发现 1：SysV x86_64 float-store 编译站点整数实参错位

- **根因**（崩溃转储 + addr2line 实证）: double 实参按 SysV 占 XMM0、不占整数槽，
  `JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value,
  int64_t recordedClassCodeIndex, int32_t *status)` 的整数槽应为
  RDI/RDX/RCX（objPtr/类索引/status）。发射代码把类索引放进 RCX、status
  放进 R8（被助手忽略），类索引值（1）被当作 status 指针。fault 指令
  `movl $0x2,(%rax)`（类翻转守卫分支），fault addr=0x1。
- **修复**: `lang/c/jit/trace_compiler.cc` SysV float store 分支改为
  RDX=runtimeFuncId（类索引）、RCX=&status（与 arm64 X2/X3、Win64
  R9/[rsp+0x20] 映射一致）。int store、float/int load 两个后端均核对无同病。
- **为何 release 不崩**: 记录从回边 1021 开始、解释执行到循环自然退出才编译，
  编译出的 trace 无回边再入；TSan 构建慢约 10 倍，sysmon 抢占落在记录中段
  使 trace 提前编译，剩余回边进入已编译码。坏站点本身与构建模式无关。
- **验证**: TSan 构建 float_only rc=0，AL_JITSTATS=1 显示 compileOk=1、
  traceEntries=1（编译码真实执行且值正确）；int_only、全量 jit 守卫 rc=0。

### 发现 2：reload 自身重载守卫夹具触发类删除结构门

- **归因更正**: 守卫失败与 TSan/构建模式无关——macOS release 二进制完全相同
  地失败。原立案的"TSan 构建限定"与"moduleInitPending_ 竞态"两个猜想均不成立。
- **根因**: 夹具 `v_self_reload` 版本只含 `reload("lib")`、丢了 Helper 类；
  类删除结构门（结构性拒绝，符合 SPEC）先于自重载框架走查生效，自重载门
  根本到不了。该守卫自结构门生效后未进入任何定向轮的选择集，红到 TSan 轮
  才暴露。
- **修复**: `tests/module/hotreload/test_hot_reload_basic.al` 的
  v_self_reload 保持与 v2 相同的 Helper 结构、只追加 reload 调用。实现不改。
- **验证**: macOS release 与 Linux TSan 均 rc=0；"cannot reload itself" 文本
  只有框架走查能产出（门被真正行使）；被拒自重载后回滚到 v2 的既有断言通过。

### 发现 3：SIGSEGV 处理器内分配（20 条 signal-unsafe 报告）

- **根因**: `AlangSigSegvHandler` → `CrashDumpBegin` → `ResolveDumpDir` 在
  信号处理器内跑 getenv + `std::filesystem::create_directories`（均分配，
  async-signal-unsafe）。
- **修复**: 新增 `CrashDumpPreresolveDir()`——main() 装完信号处理器后立即
  解析目录并 mkdir 到静态缓冲（`lang/c/vm/crash_dump.cc`、`crash_dump.h`、
  `lang/cli/main.cc`）；处理器路径（CrashDumpBegin、EmitAsanReportIfAny）
  改读缓存目录，只剩 mkdir/open/write 直接系统调用。PruneCrashDumps（正常
  关停语境）与 sysmon/gc 诊断的 ResolveDumpDir 调用（非信号语境）保持原样。
- **验证**: TSan 构建下 float_only 的 signal-unsafe 报告 20 → 0；
  AL_CRASH_DUMP_SELFTEST 在 macOS 与 Linux 均产出完整转储（缓存管线完好）。

## 守卫

两张守卫（`tests/jit/test_jit_receiver_attr_store.al`、
`tests/module/hotreload/test_hot_reload_basic.al`）修复后均 GREEN，无需改动
期望值（发现 2 改的是夹具结构，不是断言常量）。

## 残留记录（不属票面）

TSan 下 jit 类目聚焦套件因同树上另一恢复运行持有锁未跑（进程安全规则不杀）；
x86_64 jit 类目的套件级回归由下一轮三平台全量套件覆盖。macOS 聚焦
jit+module 132/133，唯一失败为 #519 争议守卫的期望常量问题（已在
`reviews/issues/tofix_issue_519.md` 记录，待审计方验收时修正）。

## 审计方验收记录（2026-12-30）

arm64 面守卫 `tests/jit/test_jit_receiver_attr_store.al`、`tests/module/hotreload/test_hot_reload_basic.al` 两种JIT 模式通过；x86_64 面以 Linux 构建主机直跑为准，见审计报告。
