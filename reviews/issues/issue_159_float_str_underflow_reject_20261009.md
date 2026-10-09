# Issue #159 — [builtin/float/低-中] `float("1e-400")` 报 ValueError——IEEE 下溢（ERANGE/次正规→0.0）被当作非法输入

- **分类**: 内置函数数值边界（float(str) 下溢路径 × §22 / IEEE 754 语义）
- **风险**: **低-中**（合法的极小浮点字面量文本被拒收：跨语言数据交换中序列化方产出的
  下溢值无法解析；与 C strtod/Python float/Go ParseFloat 行为不一致）
- **日期**: 2026-10-09
- **状态**: open

## 现象

```al
print(float("1e-400"))   # ValueError: cannot convert string to float: '1e-400'
```

IEEE 754 double 的最小次正规数约 4.9e-324，`1e-400` 是合法的十进制文本，正确语义为
下溢到 `0.0`（C `strtod` 返回 0.0 并置 ERANGE；Python `float("1e-400")` → 0.0；
Go `strconv.ParseFloat("1e-400", 64)` → 0.0, ErrRange 可查但值仍为 0）。

## 对照矩阵（实测）

| 输入 | ALang | C strtod / Python / Go |
|---|---|---|
| `float("1e-400")` | **ValueError** | 0.0 |
| `float("1e308")` | ✓ 1e308 | 1e308 |
| `float("1e309")` | 溢出路径（待与 #158 一并核对：应 inf 或报错，需 SPEC 定案） | inf/ERANGE |
| `float("1e-323")` | ✓ 正常次正规 | 1e-323 |

## 根因方向

float(str) 转换把 ERANGE 一律映射为 ValueError——未区分**上溢**（HUGE_VAL，值域
确实不可表示，报错或 inf 有讨论空间）与**下溢**（0.0，完全可表示，报错没有道理）。
§22 数值限制章未记载 float 文本转换的边界语义。修复方向：下溢返回 0.0；上溢语义
（inf vs ValueError）与 #158 int 环绕问题一并 SPEC 定案后统一实现。

## 复现测试用例

`tests/fuzz/test_float_str_underflow_reject.al`（已落盘，RED 守卫：`.expected` 钉
「三条断言全过 + PASS 行 + exit 0」；当前 ValueError exit 1，`--only fuzz` 下
FAIL 记账）。

## 复现

```bash
printf 'print(float("1e-400"))\n' > /tmp/fu.al && output/bin/al /tmp/fu.al
# ValueError: cannot convert string to float: '1e-400'
```

## 下游影响

与外部系统交换浮点文本（JSON 日志、科学计数法序列化）时，对方合法产出的极小值
文本使 ALang 解析层直接抛异常；fuzzer 语料含 `1e308` 字面量变体时该形态可被命中。
