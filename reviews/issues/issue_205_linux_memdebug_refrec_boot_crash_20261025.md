#205 — [vm/memdbg/高] AL_MEM_DEBUG=1 在 Linux x86_64 release 构建启动即崩：REFREC 帧链走偏（__builtin_return_address(1/2)）在 LTO 无帧指针下解引用垃圾栈帧

- **类别**：VM 诊断层（memdbg REFREC / 平台可移植性 × LTO）
- **风险**：**高**（`AL_MEM_DEBUG=1` 显式开启诊断层后，在 Linux x86_64 release 构建上
  必然 SIGSEGV（rc=139，2ms 内，任何含最小 mem_control 的脚本都如此）；**整套 REFREC 诊断
  工具链（#191 系列的引用核对方法）在 Linux release 不可用**，而 Linux 是权威泄漏验证
  平台；`AL_REF_REC=0` 可绕过（已验证），但该开关的存在意义（默认开启）被破坏）
- **日期**：2026-10-25
- **状态**: resolved（2026-10-27 审计方验收通过：纯净 Release 实机 AL_MEM_DEBUG=1 mem_control rc=0；状态行 2026-11-16 审计对齐）

## 观测行为（实测，Linux x86_64 释放构建 2bb77e7a 同源码）

```
AL_MEM_DEBUG=1 output/bin/al tests/gc/mem_suite/src/mem_control.al   # rc=139 SIGSEGV
AL_MEM_DEBUG=1 AL_REF_REC=0 output/bin/al ...                        # rc=0（绕过确认）
```

崩溃转储（自装 ABORT/CRASH 链）：fault addr **0x9**（近空指针），崩溃栈符号化：

```
lang::vm::memdbg::RecordRefOp(bool, unsigned long)      ← fault PC
lang::vm::GcRef(lang::vm::GcHeader*) [clone .part.0] [clone .lto_priv.6] [clone .lto_priv.0]
lang::vm::VM::StabilizeConstants(...)
lang::vm::VM::VM(...)
main
```

即 VM 构造期首个 GcRef（常量 Intern）触发 REFREC 记录即崩。macOS arm64 同树
`AL_MEM_DEBUG=1` 全天大量使用无恙，平台差异得到确认。

## 根因（定位）

`RecordRefOp`（lang/c/vm/memdbg.cc:1757）为取调用者地址执行：

```cpp
void *callerRa  = __builtin_return_address(0);
void *callerRa1 = __builtin_return_address(1);   // ← 崩点
void *callerRa2 = __builtin_return_address(2);
```

`__builtin_return_address(N>0)` 依赖完整帧指针链。`f7f420bf`（enable LTO）后
GcRef 经 LTO 生成 `.part/.lto_priv` 克隆，Linux x86_64 -O3 默认省略帧指针，
沿链向上遍历时读到垃圾「帧指针」并解引用，fault 地址 0x9。注释自述「RA(1) is best effort」，
但 best-effort 的前提是**不崩**：无帧指针时结果不是噪声，而是 SIGSEGV。

## 修复方向（开发方参考）

- 该源文件（或捕获路径函数）以 `__attribute__((optimize("no-omit-frame-pointer")))`
  标注，或在构建配置中为 memdbg.cc 单独加 `-fno-omit-frame-pointer`；
- 或改用 `backtrace()`/libunwind 捕获（代价：热路径更重；REFREC 本就运行于诊断状态，可接受）；
- 或提供 `AL_REF_REC_FRAME=0` 降级开关（仅 RA(0)）；
- 修复判据：Linux release `AL_MEM_DEBUG=1` 跑 mem_suite 全 29 语料 + 50k 环
  churn（反复创建并丢弃对象）探针 rc=0 且 REFREC 环内容有效（RA1 可解析）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §24.4（AL_MEM_DEBUG 主开关契约：release 可显式开启
  "a release binary can be sent to a downstream user with the full detector suite
  enabled"，当前 Linux release 违反该契约）。注意该开关本身尚未写入 §24（另案登记）。

## 源码证据

- `lang/c/vm/memdbg.cc` `RecordRefOp`（RA(1)/RA(2) 沿链遍历走偏）
- `f7f420bf`（LTO 启用，本崩溃的触发条件）；macOS arm64 帧指针保留差异

## 复现

```bash
# Linux x86_64 release 构建（<checkout>/output/bin/al）：
AL_MEM_DEBUG=1 output/bin/al tests/gc/mem_suite/src/mem_control.al      # rc=139
AL_MEM_DEBUG=1 AL_REF_REC=0 output/bin/al tests/gc/mem_suite/src/mem_control.al  # rc=0
```

## 关联

- #191 系列的 REFREC 逐 ref 核对方法在 Linux（权威验证平台）当前不可用，
  本工单的修复是该诊断能力在 Linux 可用的前提。
- 与 #204/#206 同日发现（同为 2026-10-25 Linux 会话）；#204/#206 已在 Linux
  以 `AL_REF_REC=0` 绕过本工单的崩溃，完成跨平台复现确认。
