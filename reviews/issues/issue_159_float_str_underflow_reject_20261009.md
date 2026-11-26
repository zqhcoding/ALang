# Issue #159 — [builtin/float/低-中] `float("1e-400")` 报 ValueError：IEEE 下溢（ERANGE/次正规→0.0）被当作非法输入

- **分类**: 内置函数数值边界（float(str) 下溢路径 × §22 / IEEE 754 语义）
- **风险**: **低-中**。合法的极小浮点字面量文本被拒绝：跨语言数据交换中，序列化方
  产出的下溢值无法解析；与 C strtod/Python float/Go ParseFloat 的行为不一致
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×2 轮 + 边界探针：1e-400→0、5e-324 次正规保真、1e309 ValueError）；SPEC §18.6 同步）

## 现象

```al
print(float("1e-400"))   # ValueError: cannot convert string to float: '1e-400'
```

IEEE 754 double 的最小次正规数约 4.9e-324，`1e-400` 是合法的十进制文本，正确语义为
下溢到 `0.0`（C `strtod` 返回 0.0 并置 ERANGE；Python `float("1e-400")` → 0.0；
Go `strconv.ParseFloat("1e-400", 64)` → 0.0, ErrRange 可查但值仍为 0）。

## 对照矩阵（修复前 → 修复后）

| 输入 | 修复前 | 修复后 | C strtod / Python / Go |
|---|---|---|---|
| `float("1e-400")` | **ValueError** | ✓ 0.0 | 0.0 |
| `float("-1e-400")` | ValueError | ✓ -0.0（== 0.0） | -0.0 |
| `float("1e-323")` | ✓ 正常次正规 | ✓ 不变 | 1e-323 |
| `float("1e308")` | ✓ 1e308 | ✓ 不变 | 1e308 |
| `float("1e309")` | ValueError | ✓ ValueError（定案保留） | inf/ERANGE |
| `float("inf")` | ✓ inf | ✓ 不变 | inf |

上溢定案：与 §2.2 源码字面量（`1e309` 编译错误 `magnitude out of double range`）
对齐，`float()` 上溢保留 ValueError（不引入 inf 静默注入）；下溢/次正规与源码字面量
行为（下溢到 0.0）对齐。

## 根因方向

float(str) 转换把 ERANGE 一律映射为 ValueError，未区分**上溢**（HUGE_VAL，值域
确实不可表示，报错或 inf 有讨论空间）与**下溢**（0.0，完全可表示，报错没有道理）。
§22 数值限制章未记载 float 文本转换的边界语义。修复方向：下溢返回 0.0；上溢语义
（inf vs ValueError）与 #158 int 环绕问题一并 SPEC 定案后统一实现。

## 复现测试用例

`tests/fuzz/test_float_str_underflow_reject.al`（GREEN 守卫：下溢两形态断言 `== 0.0`、
次正规/1e308 断言原值、上溢 try/catch 断言 ValueError，`--only fuzz` PASS）。

## 复现

```bash
printf 'print(float("1e-400"))\n' > /tmp/fu.al && output/bin/al /tmp/fu.al
# 修复后：0，rc=0
printf 'print(float("1e309"))\n' > /tmp/fo.al && output/bin/al /tmp/fo.al
# 修复后：ValueError: cannot convert string to float: '1e309'，rc=1（上溢定案保留）
```

## 修复

`float()` 内在的字符串转换（lang/c/vm/vm.cc IntrinsicType_float）对 `std::stod` 的
`out_of_range` 补充分流处理（vm.cc:11724-11746）：stod 对两个方向的 ERANGE（部分 libc
还包括可表示的次正规数）都抛异常；改为捕获后用 `strtod` 重新解析并查 `errno`：
仅 `ERANGE && |result| == HUGE_VAL`（真上溢）保留 ValueError，其余（下溢 0.0、
次正规）按 strtod 结果返回。与 §2.2 源码字面量幅度校验（上溢拒绝、下溢 0.0）对齐；
SPEC §18.6 float() 两处条目补记数值边界语义。

## 验证

- 下溢两形态（`1e-400` / `-1e-400`）解析为 0.0；次正规 `1e-323` 原值解析；
- `1e308`、`inf`、`nan` 等既有形态不变；`1e309` 上溢 ValueError 不变；
- 守卫 `fuzz/test_float_str_underflow_reject.al` 双轮 PASS（RED→GREEN）；
- `--only fuzz,builtin,basic,error,math,string` 180×2 全绿（1 个 FAIL 为 #160 的
  RED 守卫，对应问题尚未修复）。

## 下游影响

与外部系统交换浮点文本（JSON 日志、科学计数法序列化）时，对方合法产出的极小值
文本使 ALang 解析层直接抛异常；fuzzer 语料含 `1e308` 字面量变体时该形态可被命中。
