# Stage 2 JIT — Linux x86-64 跨平台验证 TODO

> 蓝军在 macOS arm64（Apple M4）本机完成 16 个 JIT 测试。Linux x86-64 由开发者/用户执行本清单。文档基于源码静态调研（`lang/c/jit/trace_compiler.cc` x86 路径 + `lang/c/vm/vm.cc` JIT 入口），未在 Linux 实跑。

## 环境前置

- Linux x86-64（glibc），gcc/g++ ≥ 11
- `bash build.sh` 全量构建（release + ASan 两种 binary 各一份）
- `output/bin/al` 可运行
- 如启用了 SELinux execmem 限制或 PaX/Grsecurity，需先 `setsebool -P allow_execmem 1` 或以 `paxctl -cm output/bin/al` 标记（见下方风险点 1）

## 已知平台差异点（源码证据）

### 1. 寄存器池（`trace_compiler.cc:42-60`）

Linux x86-64 `kGpRegPool`（13 个 GP）：
```
RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11, RBP, R12, R14, R15
```
- 含 RSI/RDI（Linux ABI 下为 caller-saved / volatile，可直接用）
- R13 在 prologue 被 push（`trace_compiler.cc:324`）但**不在 pool**——疑似作临时/scratch，确认 R13 是否被某路径隐式使用（潜在隐患）
- XMM pool：XMM0-15 全 16 个（`trace_compiler.cc:62-66`），Linux 下全 volatile，prologue **不保存** XMM——调用外部 helper（side-exit stub / HandleJitSideExit）时 XMM 可能被破坏，确认 trace 是否在调用点前 spill 了所有活跃 XMM

**对照**：Windows x64 pool 仅 11 GP（排除 RSI/RDI，见 `cross_platform_todo_windows.md`）。两平台 pool 大小不同 → 同一 trace 在 Windows 更早触发 `GP register pool exhausted`（`trace_compiler.cc:87-91`），需用更小的 trace 验证。

### 2. 可执行内存分配（`trace_compiler.cc:284-296`）

```cpp
void *mem = mmap(nullptr, nativeCodeSize, PROT_READ | PROT_WRITE | PROT_EXEC,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
```

- Linux 用 **RWX** 单段 mmap。在启用了 SELinux `deny_execmem` 或 PaX 的发行版上会返回 EACCES → JIT 全部静默失败（trace 编译后无法执行，回退解释器，性能骤降但功能正常）
- **无 MAP_JIT**（与 Apple Silicon 不同）
- 替代方案（若 RWX 被拒）：改用 `mprotect` 两段法（先 PROT_WRITE 写入，再 `mprotect(..., PROT_READ|PROT_EXEC)` 切换）——但当前代码未实现，需开发者改

**验证步骤**：
```bash
# 检查 SELinux 状态
getenforce
# 若 Enforcing，测试 JIT 是否工作
./output/bin/al tests/jit/test_equiv_int_loop.al   # 应 exit=0，输出 1999000
./output/bin/al --jit-dump tests/jit/test_jit_dump_output.al 2>&1 | grep "JIT("
# 若无 "JIT(" 行 → JIT 编译失败（mmap EACCES），需排查 execmem
```

### 3. 调用约定（`trace_compiler.cc:340-346`）

Linux x86-64 System V ABI：
- 前 6 个整型参数：RDI, RSI, RDX, RCX, R8, R9
- 返回值：RAX
- XMM0-7 传浮点参数

JIT 入口 `traceEntry(varsBase, framePtr)`（`vm.cc:8100`）传 X0=varsBase, X1=framePtr（ARM64）/ 对应 x86 寄存器。prologue（`trace_compiler.cc:321-329`）push RBX/R12-R15，Linux 下直接用 RSI/RDI 不需搬迁。

**对照**：Windows 需把 RDX/RCX（入口参数）→ RBX/R13，并搬迁 RSI/RDI（`trace_compiler.cc:340-346` 仅 Windows 路径）。Linux 不需此搬迁——确认 Linux 路径未误用 Windows 搬迁代码（`#ifdef _WIN32` 守卫是否正确）。

## 执行清单

### A. 16 个 JIT 测试 + Issue #7 守卫

```bash
# 真禁用 JIT 对照（注意：用 --jit=disable，勿用 -j=disable，见 Issue #6）
for f in tests/jit/test_*.al; do
  rm -rf tests/jit/.alc
  ./output/bin/al --jit=disable "$f" > /tmp/disable.out 2>&1
  d=$?
  rm -rf tests/jit/.alc
  ./output/bin/al "$f" > /tmp/jit.out 2>&1
  j=$?
  echo "$f: disable=$d jit=$j"
done
```

**预期**（与 macOS arm64 一致）：
- 15 个测试：`disable=0 jit=0`（JIT 与解释器结果一致）
- `test_guard_type_fail.al`：`disable=0 jit=1`（**Issue #7 守卫**，JIT 下 assert 失败）
- 若 `test_guard_type_fail` 在 Linux JIT 下 `jit=0`（通过）→ Issue #7 是 ARM64 特有，需在 issue 单补充
- 若其他测试 `disable≠0` → 平台差异 bug，记录新 issue

### B. ASan 构建验证

```bash
bash build.sh -D   # debug build，含 ASan
./output/bin/al tests/jit/test_new_object_in_loop.al   # NewObject + GC 交互
./output/bin/al tests/jit/test_inline_rollback.al       # 内联回滚 + runtime call
# 预期：0 leak/error
```

### C. --jit-dump 输出可读性

```bash
./output/bin/al --jit-dump tests/jit/test_jit_dump_output.al 2>&1 | head -20
# 应含 "Trace IR (arm64..." → 在 Linux 应为 "Trace IR (x86_64..."
# hex dump 应为 x86-64 机器码（如 48 8d ... 前缀）
```

### D. 完整测试回归

```bash
timeout 120 bash tests/run.sh --single > /tmp/linux_tests.txt 2>&1
grep -E "Total:|Passed:|Failed:" /tmp/linux_tests.txt
# 预期：主套件 408/409 + test_guard_type_fail 预期失败（Issue #7）
# mem_suite 的 FAIL_LEAK 在 Linux 是**真实**监控（VmRSS 可靠），需与 macOS 区分
```

### E. 性能基准

```bash
bash benchmark/run.sh --al-only --c-only > /tmp/linux_bench.txt 2>&1
# 对比 AGENTS.md Machine 1 (Ryzen 9800X3D) 基线，AL/C ratio 应在合理范围
# JIT 相关 benchmark（loop/for_range_n, micro/binop_int 等）不应回退
```

## 风险点与待确认

| # | 风险 | 验证方法 |
|---|------|---------|
| 1 | SELinux execmem 拒绝 RWX mmap → JIT 静默全失效 | `getenforce` + `--jit-dump` 看是否有 "JIT(" 输出 |
| 2 | R13 隐式使用未在 pool → 潜在寄存器冲突 | ASan build 跑全部 JIT 测试，看是否有 corruption |
| 3 | XMM 不保存跨 helper 调用 → 浮点 trace 结果错乱 | `test_equiv_float_loop.al` JIT vs disable 输出对比 |
| 4 | `#ifdef _WIN32` 守卫是否正确隔离 Linux/Windows 路径 | 代码审查 `trace_compiler.cc:46-53, 340-346` |
| 5 | Issue #7（GUARD_CMP side-exit 失效）是否 ARM64 特有 | A 节：`test_guard_type_fail` 在 Linux JIT 下是否也失败 |
| 6 | mem_suite FAIL_LEAK 在 Linux 是真实监控 | D 节：Linux VmRSS 可靠，若 FAIL_LEAK 需当真实泄漏查 |

## 完成判定

- A-E 全部执行，结果记录到本文件底部「执行结果」节
- 任何平台差异 → 新 issue 单（按 `plan.md §3.2` 命名协议）
- 蓝军验收后在本文件标注 ✅ 并更新 `summary.md`

## 执行结果

> （待用户/开发者填写）
