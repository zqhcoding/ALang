# Issue #543: [tsan/Linux x86_64] TSan 构建两处新发现：jit attr-store SIGSEGV（20 报告）+ reload 自身重载拒绝失效

- **分类**: vm/jit × TSan（新立，#448/#453 的 Linux TSan 判据轮产出）
- **风险**: 中（rc=139 SIGSEGV 面 + 门控失效面；TSan 构建限定）
- **日期**: 2026-12-20
- **状态**: open（取证立案；两形态均确定性复现于 TSan 构建，release 构建全绿）

## 环境

Linux x86_64（gcc 12.3 / TSan 构建，`build.sh -T`，bundle b4 = `4fa5fbf49`）。
#448/#453 的 Linux TSan 判据轮：定向守卫 3/3 零报告
（`test_gc_upvalue_alloc_trigger`、`test_co_mn_chaos`、`test_co_park_swap_invariant`，
sysmon getenv 预热修复 `4fa5fbf49` 后）；两张守卫暴露新发现：

## 发现 1：jit attr-store 在 TSan 构建 SIGSEGV（rc=139，20 报告）

`tests/jit/test_jit_receiver_attr_store.al`（#518 守卫）rc=139，20 条 TSan 报告，
形式为 **signal-unsafe call inside of a signal**：

- `AlangSigSegvHandler`（main.cc:819）→ `CrashDumpBegin`（crash_dump.cc:338）→
  `ResolveDumpDir`（crash_dump.cc:266）在 SIGSEGV 处理器内经 `std::filesystem::path`
  构造分配内存（operator new）——TSan 判 signal-unsafe。
- SIGSEGV 本体（139）在 TSan 构建下发生、release 构建不发生（release 该守卫 rc=0），
  需甄别：TSan 可见性放大的真竞态（JIT attr-store 路径，#324 家族邻面）还是
  TSan 插桩自身的行为差。崩溃处理器的分配面是既有设计（best-effort dump），
  与本 139 的触发源是两个问题，本单先立取证。

## 发现 2：reload 自身重载拒绝在 TSan 构建失效（确定性 rc=1）

`tests/module/hotreload/test_hot_reload_basic.al`（driver 第 93 行）：
"a body reloading its own module is rejected, got: /h..."——`cannot reload itself`
门（moduleInitPending_ 面的检测）在 TSan 构建下未命中，reload 走了别的路径
（返回文本以路径开头）。连续两跑确定性复现；release 构建守卫 rc=0。
嫌疑：TSan 调度下的 moduleInitPending_ 计时差或门控读面竞态。

## 复现命令

```bash
OPENSSL_ROOT_DIR=<conda-prefix> bash build.sh -T
output/bin/al tests/jit/test_jit_receiver_attr_store.al     # rc=139 + 20 报告
output/bin/al tests/module/hotreload/test_hot_reload_basic.al  # rc=1 确定性
```

## 修复方向

1. 发现 1：先甄别 139 的触发源（TSan 构建下 jit attr-store 的真竞态取证会话）；
   崩溃处理器内的分配面（ResolveDumpDir 的 path 构造）按 async-signal-safe 约束
   评估预解析/固定缓冲方案。
2. 发现 2：moduleInitPending_ 的门控读在 TSan 下的竞态甄别（原子面/锁面审读）。
