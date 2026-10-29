# Issue #225 — [vm/取证/ASan] `__asan_default_options` 在 gcc libsanitizer 旗标初始化期启动段错误：Linux ASan UT 泄漏门禁全灭

- **分类**: 运行时（crash dump × ASan 集成）/ Linux
- **风险**: **高**（Linux 上所有带该 TU 的 ASan UT 在启动即崩——泄漏门禁 UT（resume_free）三轮全 FAIL；检测能力整体下线，非单测面）
- **日期**: 2026-10-29（蓝军 ub 验收会话甄别）
- **状态**: open（红方立案待修复；引入提交 = `5a131816`（本批"keep __asan_default_options allocation-free"）——上一轮验收基线（bece1a11 + 296a3fc0）同 UT 三平台全绿，本批后 Linux 恒崩）
- **关联**: #219（取证自足四 dump 闭环依赖该函数族）/ 5ce84806（取证特性本体）/ tests/run.sh 泄漏门禁

## 观测行为（实测，ub Linux x86_64 gcc 15.2，HEAD `06122eb8`）

- 套件内：`ut/resume_free` gate1/gate2/utfocus **三轮全 FAIL**（其余 23 个 UT 全绿）。
- 手工复刻轻档 UT 链接（与 run.sh 配方一致：event_loop/crash_dump/terminal/logger +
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

`movzbl 0x7fff8000(%rsi)` 是 ASan 影子内存加载——崩溃发生在该函数自身的
插桩探针上：`__asan_default_options`（crash_dump.cc:75，getenv + 有界组串，
逻辑本身无碍）在 **libsanitizer 拦截器/影子内存完全就绪前**被
`InitializeDefaultFlags` 调用，其对 `getenv`/`strlen` 的插桩访问踩到未初始化
的拦截器返回值/影子页。

## 分布边界（实测）

- **轻档 UT（resume_free 链接形态，无 LTO）恒崩**；重档 UT（safepoint_pool，
  langobj 档案 + LTO 链接）同函数在场却三轮全绿——LTO 内联/常量折叠改变了
  探针形态。
- **macOS 不受累**（clang ASan 初始化序不同，套件 resume_free 绿）。
- 主程序（output/bin/al，release 无 ASan）不涉及。

## 修复方向

`__asan_default_options` 的实现契约 = 返回静态字符串、**不得调用任何可能被
ASan 拦截的库函数**（getenv/strlen 均在列；gcc 实现下拦截器此时尚未就绪）。
红方 `5a131816` 的"allocation-free"修复仍调用 getenv——需改为：
(a) 编译期固定串（放弃 AL_CRASH_DUMP_DIR/TMPDIR 自适应，或）
(b) 用 `__environ` 裸数组线性扫描 + 手工长度界（无拦截函数、无插桩外呼），或
(c) macOS/Windows 保留现有实现、Linux 用 (b)。
另：轻档 UT 链接形态建议同步 `-fno-sanitize=address` 标注该函数
（`__attribute__((no_sanitize("address")))`）双保险。

## 复现命令

```
# ub Linux，HEAD 06122eb8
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
