# Issue #543: [tsan/Linux x86_64] TSan 构建两处新发现：jit attr-store SIGSEGV（20 报告）+ reload 自身重载拒绝失效

- **分类**: vm/jit × TSan（新立，#448/#453 的 Linux TSan 判据轮产出）
- **风险**: 中（rc=139 SIGSEGV 面 + 门控失效面 + 信号安全面）
- **日期**: 2026-12-20
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（三形态开发方修复完成并验证，待审计方验收；修复记录见
  `reviews/issues/tofix_issue_543.md`。发现 2 的"TSan 构建"归因已更正：守卫
  失败与构建模式无关，任何平台任何构建均复现）

## 环境

Linux x86_64（gcc 12.3 / TSan 构建，`build.sh -T`，bundle b4 = `4fa5fbf49`）。
#448/#453 的 Linux TSan 判据轮：定向守卫 3/3 零报告
（`test_gc_upvalue_alloc_trigger`、`test_co_mn_chaos`、`test_co_park_swap_invariant`，
sysmon getenv 预热修复 `4fa5fbf49` 后）；两张守卫暴露新发现：

## 发现 1：jit attr-store 在 TSan 构建 SIGSEGV（rc=139，20 报告）——已修复

`tests/jit/test_jit_receiver_attr_store.al`（#518 守卫）rc=139。根因
（崩溃转储 + addr2line 实证）：x86_64 SysV float-store 编译站点的整数实参
寄存器错位——double 实参占 XMM0 但**不占用整数槽**，`JitStoreAttrFloat` 的
recordedClassCodeIndex 应落 RDX、status 指针应落 RCX；实际发射把类索引放进
RCX、status 放进 R8（后者被助手忽略）。类索引值 1 被当作 status 指针解引用，
fault 指令 `movl $0x2,(%rax)`、fault addr=0x1（崩溃转储 fault pc=文件偏移
0x6fa750 = JitStoreAttrFloat 类翻转守卫分支）。arm64（X2/X3）与 Win64
（R9/[rsp+0x20]）映射正确，仅 SysV float store 分支错位。

release 构建不触发的原因：kHotThreshold=1021 回边后开始记录、解释执行到循环
自然退出才编译，编译出的 trace 无回边可再入（坏站点不执行）；TSan 构建解释器
慢约 10 倍，sysmon 抢占落在记录中段使 trace 提前编译，剩余回边进入已编译码。
坏站点本身是确定性的 ABI 错误，任何执行到该站点的构建都崩。

## 发现 2：reload 自身重载拒绝失效——归因更正 + 已修复

`tests/module/hotreload/test_hot_reload_basic.al` 守卫 RED：driver 93 行
selfReload 拿到的是 `reload: class 'Helper' in module 'lib' was removed`。
**与 TSan 无关**：macOS release 二进制完全相同地失败（原始归因错误，此处更正）。
根因：守卫夹具 `v_self_reload` 版本只含 `reload("lib")`、丢了 Helper 类，
`377dc905d`（类删除结构门）生效后 reload 在结构检查处即被正确拒绝（符合 SPEC），
自重载框架走查（import.cc 帧 walk）根本到不了。本会话各 release 轮均为定向
守卫选择、未跑过该守卫，红到 TSan 轮才暴露。实现正确，修夹具：v_self_reload
保持与 v2 相同的 Helper 结构、只追加 reload 调用，让体真正运行、走查真正拦截
（"cannot reload itself" 文本只有框架走查能产出）。

## 发现 3：崩溃处理器内分配（20 条 signal-unsafe 报告）——已修复

`AlangSigSegvHandler` → `CrashDumpBegin` → `ResolveDumpDir` 在 SIGSEGV
处理器内经 `std::filesystem::path` 构造分配（operator new）。修复：启动期
`CrashDumpPreresolveDir()`（main 装完信号处理器后立即解析并 mkdir 到静态
缓冲），处理器路径（CrashDumpBegin / EmitAsanReportIfAny）改读缓存目录，
仅剩直接系统调用（mkdir/open/write）。修复后 TSan 构建下同一守卫
signal-unsafe 报告 20 → 0。

## 复现命令

```bash
OPENSSL_ROOT_DIR=<conda-prefix> bash build.sh -T
output/bin/al tests/jit/test_jit_receiver_attr_store.al     # 修复前 rc=139 + 20 报告
output/bin/al tests/module/hotreload/test_hot_reload_basic.al  # 修复前 rc=1（与构建模式无关）
```

## 验证记录（Linux x86_64 TSan 构建 + macOS arm64 release，2026-12-20）

- 修复 1：float_only 变体 rc=0，AL_JITSTATS=1 显示 compileOk=1、
  traceEntries=1（编译后的 float trace 真实执行且断言通过）；int_only rc=0；
  全量 jit 守卫 rc=0。
- 修复 2：夹具修正后 macOS release 与 Linux TSan 均 rc=0，自重载门真正被
  行使（错误文本 "cannot reload itself" 只有框架走查产出），回滚断言
  （被拒自重载后回到 v2）通过。
- 修复 3：TSan 构建下 signal-unsafe 报告 20 → 0；AL_CRASH_DUMP_SELFTEST
  在 macOS 与 Linux 均产出完整转储文件（缓存目录管线完好）。

## 2026-12-20 发现 2 收口（macOS release 复盘，非 TSan 竞态）

发现 2 的门未命中与 moduleInitPending_/TSan 无关，release 构建同样确定性失败
（A/B：上游 HEAD `b6a76f12f` worktree 构建后复跑同守卫 rc=1，同文本）。

真实根因：守卫的自重载体（`v_self_reload.al`）内容只有 `reload("lib")`，与在役
修订结构不兼容（缺 class Helper）。#532 的类删除结构门（`377dc905d`）在体运行
**之前**拒绝安装（CheckModuleStructureCompatible 位于 ReloadModule 入口帧扫描
之后、体帧压栈之前），自重载检测根本没有执行机会——driver 的 CatchReload 捕到
的是结构门报错，文本以路径开头即源于此。自重载门本身工作正常：结构兼容的自重载
体（含 Helper + 末尾 reload("lib")）安装后体真实运行，嵌套 reload 被
"cannot reload itself while its body is still running" 确定性拒绝（最小复现实测）。

修复：`tests/module/hotreload/test_hot_reload_basic.al` 的自重载体改为与在役修订
结构兼容（保留 Helper 形状，末尾追加 reload("lib")），场景回到门的真实路径，
守卫转绿。上游同日以 `cb0032182` 落地了同一夹具修正（独立收敛到同一根因与修法），
修复记录见 `reviews/issues/tofix_issue_543.md`；本会话在该修正落地后的合入树上
复跑守卫转绿。发现 2 从本单移除，按已修归档。
