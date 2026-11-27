#260 — [jit/x86·致命] 字符串下标 trace 家族在 x86-64 上误编译 else 分支内层字符串相等比较：`c == "z"` 99% 误判假（静默错值），arm64 上同一代码测试通过

## 分类

- 类别：JIT trace 编译正确性（x86-64 后端 / 字符串下标 + 借出字符槽 + 字符串相等比较）
- 风险：**致命**（JIT 默认启用下静默产出错误计算结果，无崩溃无告警；字符串扫描/统计类用户代码直接拿错数）
- 日期：2026-11-04
- **状态**: resolved（2026-11-07 审计方验收：Ubuntu 主机 x86-64 三守卫验证在案，本机 arm64 test_str_subscript_trace.al 直跑通过；Windows 主机 MSVC 终验因该平台无法复测，按裁定以代码审阅验收）


## 观测行为（实测，Ubuntu 主机 Linux x86-64，HEAD `cab9d112`）

门禁双轮失败 + 直跑 3/3 确定性（`tests/jit/test_str_subscript_trace.al`，assert `one 'z' per window` 失败）：

```bash
output/bin/al -j=disable tests/jit/test_str_subscript_trace.al   # PASS（解释器值语义正确）
output/bin/al tests/jit/test_str_subscript_trace.al              # FAIL 3/3（rc=1，确定性）
```

数值探针（同形状内联，4000 窗口 × 26 字符）：

| 形态 | 解释器 | JIT (x86-64) | JIT (arm64 macOS) |
|---|---|---|---|
| `hitA`（if 臂 `c == "a"`） | 4000 ✓ | 4000 ✓ | 4000 ✓ |
| `sumZ`（else 嵌套 `c == "z"`） | 4000 ✓ | **41** ✗ | 4000 ✓ |

- 失败不对称：if 臂的外层比较正确，else 分支内层的第二次字符串相等比较 99% 误判假（41/4000 偶然为真，疑似与部分窗口的状态相关）。
- 无崩溃、无 guard 失败报错，**错误结果完全静默产出**。

## 根因方向

嫌疑集中在本批 JIT 覆盖扩展提交的 x86-64 后端：

1. `0274438b`（string-subscript traces + **exit-kind fitness policy**）：fitness 策略对 else 嵌套形状的 side-exit 分类可能把「内层比较翻转」误标记为可驻留（stay-in-trace）方向，或 forward-merge jump 的延续记录在 x86 上错算标志位；
2. `c3530a21`（char-subscript 结果按 **borrow slot** 下发）：借出槽（interned char 指针 + tag）跨 if/else merge 的寄存器/栈槽复用在 x86 代码生成中被覆盖，第二次比较读到陈旧或错位的槽；
3. arm64 路径正确，提示这是 arch 专属的编码错误（条件码、标志位读取、槽位分配差异），而非语义设计错误。对照 `13f82cc8` 的 arm64 guard 修复模式（IntCmpToCond/FloatCmpToCond 分流）排查 x86 的字符比较 guard 条件码。

## 影响

- 默认 JIT 配置下所有走热路径的字符串下标+相等比较的 else 嵌套形状静默错值；命中范围很广（解析器、过滤器、扫描器类代码）。
- 门禁拦截有效（jit 类目守卫在场即红），但任何未跑守卫的下游应用直接得到错误结果。

## 复现命令

```bash
# Ubuntu 主机（Linux x86-64）
output/bin/al tests/jit/test_str_subscript_trace.al                    # rc=1 确定性（3/3 + 双轮）
output/bin/al -j=disable tests/jit/test_str_subscript_trace.al         # rc=0（解释器对照）
# macOS arm64 同提交 rc=0（审计方本机双轮全绿）——平台分叉锚点
```

## 证据

- 数值探针输出（sumZ=41 vs 4000）内嵌本工单；raw 输出为临时文件不入树。

## 追加观察（2026-11-04 Windows 主机矩阵）

- **同族第二张**：`jit/test_subscript_dict_trace.al`（dict-subscript trace，`3b095e87`）在 Windows 主机（x86-64 MSVC）三模式全败：`AssertionError: per-window sum 0,2,..,38 = 380`（grand 总和错值，静默）；同一测试在 Ubuntu 主机（x86-64 gcc）与本机（arm64）均通过。同一 x86-64 家族在不同工具链下表现分叉，指向 arch 相关编码错误叠加工具链优化差异。
- **矩阵上下文干扰注记**：`jit/test_if_else_trace.al` 在 Windows 主机矩阵三模式报红但直跑 PASS（`ifelse-trace-ok`），属于矩阵上下文抖动，非本族稳态失败；甄别时以直跑为准。
- 嫌疑范围收窄：#260 主案（str 下标 else 比较）+ 本追加（dict 下标累加）均为「下标 trace 家族 × x86 后端」，与 `c3530a21`（char borrow slot）/`0274438b`/`3b095e87` 的 x86 编码相关；建议开发方以 x86 汇编对照 arm64 排查同形状的槽位分配与标志位读取。

## 追加观察二（2026-11-04 Windows 主机干净轮 @ `06268146`）

- **`test_if_else_trace.al`（2049851f 覆盖扩展形状锁）在 Windows 主机三模式全败**：程序输出正确（`ifelse-trace-ok`，rc=0），但 `.expected` 的 `Trace IR` 段比对失败：`--jit-dump` 在 x86-64 上**零 dump 输出**（recording 在发 IR 前 abort）。arm64 上同形状正常产出 IR。也就是说，x86 后端对这些形状连录制完成都做不到，与主案的误编译同属「下标/if-else trace × x86 后端」缺陷家族。
- 修复锚点汇总：str 下标（Ubuntu 主机+Windows 主机双 x86 工具链误编译，静默错值）、dict 下标（Windows 主机误编译，Ubuntu 主机 通过）、if-else 形状（双 x86 录制 abort，无 IR）。arm64 全部通过，按 13f82cc8 的先例做 x86 与 arm64 的代码生成对照（条件码/槽位分配/exit-kind 分类）。
