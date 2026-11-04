#260 — [jit/x86·致命] 字符串下标 trace 家族在 x86-64 上误编译 else 分支内层字符串相等比较：`c == "z"` 99% 误判假（静默错值），arm64 同代码绿

## 分类

- 类别：JIT trace 编译正确性（x86-64 后端 / 字符串下标 + 借出字符槽 + 字符串相等比较）
- 风险：**致命**（JIT 默认启用下静默产出错误计算结果，无崩溃无告警；字符串扫描/统计类用户代码直接拿错数）
- 日期：2026-11-04
- 状态：open（红方认领）

## 观测行为（实测，ub Linux x86-64，HEAD `cab9d112`）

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

- 失败不对称：if 臂的外层比较正确，else 分支内层的第二次字符串相等比较 99% 误判假（41/4000 偶然为真——疑似部分窗口状态相关）。
- 无崩溃、无 guard 失败报错——**纯静默错值**。

## 根因方向

嫌疑面为本批 JIT 覆盖扩展提交的 x86-64 侧：

1. `0274438b`（string-subscript traces + **exit-kind fitness policy**）——fitness 策略对 else 嵌套形状的 side-exit 分类可能把「内层比较翻转」误标记为可驻留（stay-in-trace）方向，或 forward-merge jump 的延续记录在 x86 上错算旗标；
2. `c3530a21`（char-subscript 结果按 **borrow slot** 下发）——借出槽（interned char 指针 + tag）跨 if/else merge 的寄存器/栈槽复用在 x86 代码生成中被覆盖，第二次比较读到陈旧/错位槽；
3. arm64 路径正确提示为 arch 专属编码错误（条件码/旗标读取/槽位分配差异），非语义设计错误——对照 `13f82cc8` 的 arm64 guard 修复模式（IntCmpToCond/FloatCmpToCond 分流）排查 x86 的字符比较 guard 条件码。

## 影响

- 默认 JIT 配置下所有走热路径的字符串下标+相等比较的 else 嵌套形状静默错值；命中面广（解析器/过滤器/扫描器类代码）。
- 门禁拦截有效（jit 类目守卫在场即红），但任何未跑守卫的下游应用直接吃错数。

## 复现命令

```bash
# ub（Linux x86-64）
output/bin/al tests/jit/test_str_subscript_trace.al                    # rc=1 确定性（3/3 + 双轮）
output/bin/al -j=disable tests/jit/test_str_subscript_trace.al         # rc=0（解释器对照）
# macOS arm64 同提交 rc=0（蓝军本机双轮全绿）——平台分叉锚点
```

## 证据

- 数值探针输出（sumZ=41 vs 4000）内嵌本单；raw 输出为临时文件不入树。
