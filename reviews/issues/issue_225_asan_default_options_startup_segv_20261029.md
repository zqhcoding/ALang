# Issue #225: [vm/现场排查/ASan] `__asan_default_options` 在 gcc libsanitizer 标志初始化期启动段错误：Linux ASan UT 泄漏门禁全部失效

- **分类**: 运行时（crash dump × ASan 集成）/ Linux
- **风险**: **高**（Linux 上所有链接该 TU 的 ASan UT 在启动阶段就崩——泄漏门禁 UT（resume_free）三轮全 FAIL；整个泄漏检测能力下线，不只是个别单测的问题）
- **日期**: 2026-10-29（审计方在 Ubuntu 主机的验收会话中甄别）
- **状态**: resolved（2026-11-04 审计方独立验收通过：在 Ubuntu 主机上真实重建轻档 UT 复验；状态行经 2026-11-16 审计对齐）
- **关联**: #219（现场排查四份 dump 的自足闭环依赖这一组函数）/ 5ce84806（现场排查特性本体）/ tests/run.sh 泄漏门禁

## 观测行为（实测，Ubuntu 主机 Linux x86_64 gcc 15.2，HEAD `06122eb8`）

- 套件内：`ut/resume_free` gate1/gate2/utfocus **三轮全 FAIL**（其余 23 个 UT 全部通过）。
- 手工复刻轻档 UT 的链接命令（与 run.sh 的配方一致：event_loop/crash_dump/terminal/logger +
  7 个模块适配器 + `-fsanitize=address`）：

```
ASAN_OPTIONS=detect_leaks=1 /tmp/utfree/resume_free   → rc=139，零输出 ×4
ASAN_OPTIONS=detect_leaks=0 /tmp/utfree/resume_free   → rc=0（1 次，初始化态竞速）
```

- gdb 崩点（启动期，`_dl_init → AsanInitFromRtl → AsanInitInternal →
  InitializeFlags → InitializeDefaultFlags (asan_flags.cpp:121) →
  __asan_default_options+175`）：

```
=> 0x5555555900cf <__asan_default_options+175>: movzbl 0x7fff8000(%rsi),%esi
   rsi = 0xaaaaaac0144   ← 垃圾指针（getenv 返回值经插桩影子读）
```

`movzbl 0x7fff8000(%rsi)` 是 ASan 影子内存加载。崩溃发生在该函数自身的
插桩探针上：`__asan_default_options`（crash_dump.cc:75，getenv + 有界拼串，
逻辑本身没有问题）在 **libsanitizer 拦截器和影子内存完全就绪之前**就被
`InitializeDefaultFlags` 调用，它内部对 `getenv`/`strlen` 的插桩访问踩到了尚未初始化的
拦截器返回值或影子页。

## 受影响配置的分布（实测）

- 轻档 UT（resume_free 链接形态，无 LTO）每一次都崩；重档 UT（safepoint_pool，
  langobj 档案 + LTO 链接）同一函数在场却三轮全部通过：LTO 的内联与常量折叠
  改变了探针的形态。
- macOS 不受影响（clang ASan 初始化顺序不同，套件内 resume_free 通过）。
- 主程序（output/bin/al，release 无 ASan）不涉及。

## 修复方向

`__asan_default_options` 的实现契约：只返回静态字符串，**不得调用任何可能被
ASan 拦截的库函数**（getenv、strlen 都在其列；gcc 实现下拦截器此时尚未就绪）。
开发方 `5a131816` 的"allocation-free"修复仍然调用了 getenv，需要改为：
(a) 编译期固定字符串（放弃 AL_CRASH_DUMP_DIR/TMPDIR 自适应）；或者
(b) 对 `__environ` 裸数组做线性扫描，手工限定长度上界（不调用拦截函数、无插桩外呼）；或者
(c) macOS/Windows 保留现有实现，Linux 采用 (b)。
另外：轻档 UT 链接形态下，建议同时给该函数标注 `-fno-sanitize=address`
（`__attribute__((no_sanitize("address")))`），作为第二重防护。

## 复现命令

```
# Ubuntu 主机 Linux，HEAD 06122eb8
c++ -std=c++17 -O2 -o /tmp/utfree/resume_free tests/ut/resume_free/test_resume_free.cc \
  lang/c/vm/event_loop.cc lang/c/vm/crash_dump.cc lang/c/vm/core/io/terminal.cc \
  lang/common/logger.cc modules/pty/pty_adapter.cc modules/os/os_adapter.cc \
  modules/os/os_context.cc modules/fs/fs_adapter.cc modules/fs/fs_context.cc \
  modules/common/blocking_queue.cc modules/common/coro_completion.cc \
  -I lang/c/vm -I lang -I lang/c -fsanitize=address \
  -I modules/pty -I modules/common -I modules/os -I modules/fs -I lang/api -lpthread -ldl
ASAN_OPTIONS=detect_leaks=1 /tmp/utfree/resume_free   # rc=139 零输出
ASAN_OPTIONS=detect_leaks=1 gdb -batch -ex run -ex bt --args /tmp/utfree/resume_free
```
