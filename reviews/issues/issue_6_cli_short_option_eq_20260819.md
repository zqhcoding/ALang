# Issue 6 — CLI 短选项 `-j=disable` 未剥离前导 `=` 导致 JIT 实际未禁用

- **问题编号**: 6
- **问题分类**: CLI 选项解析 bug（argp 短选项等号形式）
- **风险等级**: 高（蓝军用 `-j=disable` 做"解释器对照"时 JIT 仍开着，导致对照基线失效、误判 bug 归属；用户禁用 JIT 的预期被静默忽略）
- **日期**: 2026-08-19
- **状态**: **fixed，待蓝军验收**（2026-08-20 开发者完成 Linux/Windows 验证）
- **来源**: Stage 2 JIT 专项测试预工作中发现——`-j=disable` 与 `--jit=disable` 行为不一致

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` CLI：`-j, --jit[=disable]` 启用 JIT 编译（默认启用）；`--jit=disable` 禁用。短/长形式应等价。
- `lang/cli/options.cc:93` 帮助文本：`-j, --jit[=disable]  Enable JIT compilation` —— 暗示 `-j=disable` 合法。

## 实际实现源码证据

`lang/cli/options.cc:299-301`（argp `ParseOption`，macOS/Linux 路径）：

```cpp
case 'j':
  arguments->jitEnabled = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
  break;
```

GNU argp 对短选项 `-j=disable` 的处理：把 `=disable`（**含前导 `=`**）整体作为 `arg` 传入。于是 `strcmp("=disable", "disable") != 0`、`strcmp("=disable", "0") != 0` → `jitEnabled = true`（JIT 保持启用）。

而长选项 `--jit=disable` 由 argp 剥离 `=`，传入 `arg="disable"` → 比较命中 → `jitEnabled = false`。

## 复现实验（2026-08-19，release binary `output/bin/al`，macOS arm64）

最小复现脚本（循环中变量 int→float 变更，m=1001 时 JIT bug 触发见 Issue #7）：

```al
# /tmp/dbgZ.al
v = 0
acc = 0
i = 0
while i < 3000 {
    if i == 1001 { v = 0.5 }
    acc = acc + v
    i = i + 1
}
<: "v="; <: v; <: "acc="; <: acc
```

各形式禁用 JIT 的输出对照（m=1001）：

| CLI 形式 | 输出 | JIT 实际状态 |
|----------|------|-------------|
| `-j=disable` | `v=0 acc=0` | **仍启用**（JIT bug 复现） |
| `-j disable` | `v=0.5 acc=999.5` | 禁用（正确） |
| `-jdisable` | `v=0.5 acc=999.5` | 禁用（正确） |
| `--jit=disable` | `v=0.5 acc=999.5` | 禁用（正确） |
| `--jit disable` | `v=0.5 acc=999.5` | 禁用（正确） |

仅 `-j=disable` 一种形式失效。`-r=disable`（line 117/同模式）、`-b=disable`（line 296/同模式）应同样受影响（未逐一验证，但代码模式一致）。

## 危害与现象

- 蓝军/用户用 `-j=disable` 期望禁用 JIT，实际 JIT 仍开 → 解释器对照基线失效，可能误判 bug 归属（本次即误将 JIT bug 当解释器 bug 调查许久）。
- 性能调优时用户以为关闭了 JIT，实际未关，benchmark 数据失真。
- 与 `--jit=disable` 行为不一致，违反 CLI 一致性预期。

## 修复方案（附补丁，蓝军建议）

在 `case 'j'`（及同模式的 `'r'`/`'b'`）比较前剥离前导 `=`：

```diff
--- a/lang/cli/options.cc
+++ b/lang/cli/options.cc
@@ static error_t ParseOption(int key, char *arg, struct argp_state *state) {
+  // argp passes "=disable" (with leading '=') for short options like -j=disable;
+  // long options --jit=disable have the '=' stripped. Strip a leading '=' so
+  // both forms behave identically.
+  if (arg != nullptr && arg[0] == '=') { ++arg; }
   struct arguments *arguments = (struct arguments *)state->input;
   LOG_OUT << "key: " << std::hex << key;
   switch (key) {
```

放在 `ParseOption` 顶部 switch 之前，对 `'j'`/`'r'`/`'b'` 等所有带值短选项统一生效。Windows 路径 `GetOptionsWin`（line 207-222）已用 `shortArg = &arg[j+1]` 跳过短选项字母，`=disable` 会作为 `=disable` 传入 `ParseOptionWin`（line 117/125/127 同样 strcmp 比较）——同样需要剥离，建议在 `ParseOptionWin` 顶部加同样一行。

## 复现测试用例

最小复现（临时文件，无需新增到 tests/）：

```al
# 用 m=1001 触发 Issue #7 的 JIT bug；-j=disable 应禁用 JIT 使结果正确
v = 0; acc = 0; i = 0
while i < 3000 { if i == 1001 { v = 0.5 }; acc = acc + v; i = i + 1 }
<: v   # -j=disable 错误输出 0；--jit=disable 正确输出 0.5
```

## 备注

- 蓝军已按纪律不改 ALang 实现；附补丁供开发者合入。
- 此 bug 直接导致 Issue #7 的调查路径复杂化（误判为解释器 bug）。修复后应回归验证两种禁用形式等价。

## 开发者修复记录（2026-08-20）

- `lang/cli/options.cc` 的 POSIX `ParseOption` 与 Windows `ParseOptionWin` 均统一剥离参数前导 `=`。
- `-j=disable`、`-r=disable`、`-b=disable` 因而与对应长选项等价。
- Linux release 与 Windows ASan 均验证 `-j=disable tests/jit/test_guard_cmp_flip_int.al` exit 0。
- 状态仅更新为 fixed；待蓝军独立回归后再改为 resolved。
