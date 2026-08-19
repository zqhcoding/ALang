# Stage 2 JIT — Windows x64 跨平台验证 TODO

> 蓝军在 macOS arm64（Apple M4）本机完成 16 个 JIT 测试。Windows x64 由开发者/用户执行本清单。文档基于源码静态调研（`lang/c/jit/trace_compiler.cc` Windows 路径），未在 Windows 实跑。

## 环境前置

- Windows 10/11 x64，MSVC（`cl.exe`）或 MinGW-w64
- PowerShell：`.\build.ps1` 全量构建
- `.\output\bin\al.exe` 可运行
- `.\tests\run.ps1` 测试脚本（含 `jit` 类别，见 `tests/run.ps1`）

## 已知平台差异点（源码证据）

### 1. 寄存器池（`trace_compiler.cc:42-60`）

Windows x64 `kGpRegPool`（11 个 GP，`#ifdef _WIN32` 路径）：
```
RAX, RCX, RDX, R8, R9, R10, R11, RBP, R12, R14, R15
```
- **排除 RSI/RDI**（Windows x64 ABI 下为 callee-saved / non-volatile，prologue 未保存，故排除）
- 比 Linux 少 2 个 GP（13→11）→ 同一 trace 更早触发 `GP register pool exhausted`（`trace_compiler.cc:87-91`）
- XMM pool：XMM0-15 全 16 个（同 Linux），但 **Windows x64 ABI 保证 XMM6-15 callee-saved**，调用外部 helper 时 XMM6-15 不会被破坏（比 Linux 更宽松）——XMM0-5 仍 volatile

**对照**：Linux 含 RSI/RDI（13 GP）。两平台 pool 不同 → 需确认 trace IR 的寄存器需求是否在 11 个以内（多数 trace 应足够，但长 trace 可能溢出）。

### 2. 可执行内存分配（`trace_compiler.cc:277-282`）

```cpp
void *mem = VirtualAlloc(nullptr, nativeCodeSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
FlushInstructionCache(GetCurrentProcess(), mem, nativeCodeSize);
```

- Windows 用 `VirtualAlloc` 单段 RWX + `FlushInstructionCache`（必填，Windows 要求改后刷新指令缓存）
- 无 SELinux / execmem 限制（Windows 无此概念）
- DEP（Data Execution Prevention）默认允许 VirtualAlloc RWX（除非 Configurable DEP Policy 禁止，罕见）

### 3. 调用约定（`trace_compiler.cc:340-346`）

Windows x64 ABI（与 Linux 差异显著）：
- 前 4 个整型参数：RCX, RDX, R8, R9（Linux 是 RDI, RSI, RDX, RCX, R8, R9）
- 返回值：RAX
- 调用者/被调用者保存：RBX, RBP, RDI, RSI, R12-R15 callee-saved（Windows 把 RSI/RDI 也算 callee-saved）
- 影子空间（shadow space）：调用外部函数前需预留 32 字节栈空间（Linux 无此要求）

JIT prologue（`trace_compiler.cc:321-346`）Windows 路径：
- push RBX, R12-R15（line 321-326）
- **额外 push RAX**（line 329）——为 16 字节栈对齐 + 影子空间
- 把入口参数 RDX/RCX → RBX/R13（line 340-341），搬迁 RSI/RDI → RBX/R13（line 343-344，注释 "Windows prologue's extra push RAX"）

**风险**：搬迁逻辑若 `#ifdef _WIN32` 守卫错误（漏迁/多迁），会导致 JIT 入口读到错误参数 → trace 立即 crash 或静默错算。需确认 `vm.cc:8100` 传参顺序（`varsBase, framePtr`）与 Windows 搬迁目标寄存器一致。

### 4. 测试脚本（`tests/run.ps1`）

- `tests/run.ps1` 含 `jit` 类别（与 `tests/run.sh` 对应）
- Windows 无 `timeout` 等价物——`run.ps1` 内部应有用超时机制（确认是否有 `Start-Process -Timeout` 或等价）
- `.alc` 缓存路径分隔符：Windows 用 `\`，脚本需正确处理

## 执行清单

### A. 16 个 JIT 测试 + Issue #7 守卫

```powershell
# 注意：用 --jit=disable，勿用 -j=disable（见 Issue #6，CLI 短选项等号形式未剥离前导 =）
$tests = @(
  'test_equiv_int_loop','test_equiv_float_loop','test_guard_type_fail','test_guard_cmp_evict',
  'test_untraceable_try_catch','test_untraceable_str_concat','test_inline_threshold_exceed','test_inline_rollback',
  'test_jit_disable_cli','test_int_overflow_equiv','test_new_object_in_loop','test_load_subscript',
  'test_load_global','test_nested_loops','test_cmp_ops_full','test_jit_dump_output'
)
foreach ($t in $tests) {
  Remove-Item -Recurse -Force tests\jit\.alc -ErrorAction SilentlyContinue
  $d = Start-Process -FilePath .\output\bin\al.exe -ArgumentList "--jit=disable","tests\jit\$t.al" -NoNewWindow -Wait -PassThru -RedirectStandardOutput tmp.txt
  $dCode = $d.ExitCode
  Remove-Item -Recurse -Force tests\jit\.alc -ErrorAction SilentlyContinue
  $j = Start-Process -FilePath .\output\bin\al.exe -ArgumentList "tests\jit\$t.al" -NoNewWindow -Wait -PassThru -RedirectStandardOutput tmp2.txt
  $jCode = $j.ExitCode
  Write-Host "$t : disable=$dCode jit=$jCode"
}
```

**预期**（与 macOS arm64 一致）：
- 15 个测试：`disable=0 jit=0`
- `test_guard_type_fail.al`：`disable=0 jit=1`（**Issue #7 守卫**）
- 若 `test_guard_type_fail` Windows JIT 下 `jit=0`（通过）→ Issue #7 是 ARM64 特有
- 若 GP pool 溢出（11 个不够）→ 长 trace（如 `test_inline_threshold_exceed`）可能 `jit!=0` 且 stderr 含 "GP register pool exhausted"

### B. --jit-dump 输出

```powershell
.\output\bin\al.exe --jit-dump tests\jit\test_jit_dump_output.al 2>&1 | Select-Object -First 20
# 应含 "Trace IR (x86_64..." + Windows x64 机器码
```

### C. 完整测试回归

```powershell
.\tests\run.ps1   # 含 jit 类别
# 预期：主套件通过率与 macOS 一致（仅 test_guard_type_fail 预期失败 + mem_suite 视情况）
```

### D. 寄存器压力测试（Windows 特有）

因 Windows pool 仅 11 GP，构造需要 >11 个活跃变量的 trace：

```al
# 临时文件：12+ 局部变量同时活跃
a0=0; a1=0; a2=0; ... a11=0; a12=0   # 13 个变量
while i < 2000 {
    a0 = a0 + i; a1 = a1 + i; ... a12 = a12 + i
    i = i + 1
}
```
（注：A-Lang 不允许 `;` 分隔，需用换行；上面为伪码示意）

**预期**：若 `GP register pool exhausted` → trace abort 回退解释器，结果正确但性能下降。记录此为 Windows 特有约束。

## 风险点与待确认

| # | 风险 | 验证方法 |
|---|------|---------|
| 1 | RSI/RDI 排除导致 GP pool 不足 → 长 trace abort | A + D 节：看 "GP register pool exhausted" |
| 2 | `#ifdef _WIN32` 守卫隔离 RSI/RDI 搬迁逻辑是否正确 | 代码审查 `trace_compiler.cc:46-53, 340-346` |
| 3 | 影子空间 32 字节预留是否正确（调用 helper 时栈对齐）| ASan/Debug build 跑 JIT 测试，看是否有栈损坏 |
| 4 | `tests/run.ps1` 是否有超时机制（防无限循环卡死）| 看 `run.ps1` 源码；Issue #7 m=1000 会无限循环 |
| 5 | Issue #7 是否 ARM64 特有 | A 节：`test_guard_type_fail` Windows JIT 结果 |
| 6 | DEP 策略是否阻止 VirtualAlloc RWX（罕见）| `--jit-dump` 看是否有 "JIT(" 输出 |
| 7 | XMM6-15 callee-saved 假设是否被 JIT prologue 违反 | 代码审查：JIT 是否在调用 helper 后依赖 XMM6-15 未变 |

## 完成判定

- A-D 全部执行，结果记录到本文件底部「执行结果」节
- 任何平台差异 → 新 issue 单
- 蓝军验收后标注 ✅ 并更新 `summary.md`

## 执行结果

> （待用户/开发者填写）
