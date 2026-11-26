# Issue #158 — [builtin/int/低-中] `int("9223372036854775808")`（INT64_MAX+1）环绕为 INT64_MIN，更大值才报 ValueError，同一函数存在两种越界行为

- **分类**: 内置函数边界一致性（int(str) 的溢出路径分叉，涉及 §22 数值限制）
- **风险**: **低-中**（越界输入有一半概率静默环绕，得到符号相反的错值，另一半概率正确报错；
  在数据驱动解析的场景中，脏值会被继续传播）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过：守卫跑 2 轮，加边界探针，INT64_MAX+1 和
  0xFFFFFFFFFFFFFFFF 抛 ValueError，MAX 与 0x7FFF... 正常；SPEC §18.6 已同步）

## 现象

```al
print(int("9223372036854775808"))    # -9223372036854775808（环绕，rc=0）
print(int("99999999999999999999999"))  # ValueError（正确）
```

输入恰好为 INT64_MAX+1（2^63）时走环绕路径，位数更多的数字串走报错路径。边界上只差 1 位，行为却分叉：

| 输入 | 修复前 | 修复后 |
|---|---|---|
| `"9223372036854775807"`（MAX） | ✓ 9223372036854775807 | 不变 |
| `"-9223372036854775808"`（MIN） | ✓ -9223372036854775808 | 不变 |
| `"9223372036854775808"`（MAX+1） | **-9223372036854775808**（环绕） | ValueError |
| `"-9223372036854775809"`（MIN-1） | 同样环绕 | ValueError |
| `"18446744073709551616"`（2^64） | ValueError（长度拦截） | ValueError（统一） |
| `"0xFFFFFFFFFFFFFFFF"`（hex 2^64-1） | 同样环绕（hex 路径） | ValueError |
| `"99999999999999999999999"`（23 位） | ✓ ValueError | 不变 |

## 根因方向

int(str) 的字符串到整数转换（内置模块 conv 路径）逐位累积 `acc = acc*10 + d`，
只用「是否还有剩余字符」或独立的范围前置检查来判定合法性。2^63 恰好落在 int64
位宽之内，不触发溢出信号；更大的值则靠实现细节（如长度预判）才被拦截。对照 #65
的修复：当时对负越界下标确立了「报错而非钳制」原则。§22 数值限制章是本单的
SPEC 依据：越界转换应统一抛 ValueError（strtol 的 ERANGE 语义）。

## 期望

`int()` 对任何超出 [-2^63, 2^63-1] 的数字串统一抛 ValueError。同理，`float()` 的
HUGE_VAL/ERANGE 路径一并核对（关联观察项：`float("1e-400")` 应解析为 0.0 而非报错，
见 #159；上溢与下溢两个方向的语义需要一并定案写入 §22）。

## 复现测试用例

`tests/fuzz/test_int_str_int64_wrap.al`（GREEN 守卫：四个越界形态（MAX+1 / MIN-1 /
2^64 / hex 2^64-1）均用 try/catch 断言抛出 ValueError，边界值 MAX/MIN 正常解析，
`--only fuzz` 通过）。

## 复现

```bash
printf 'v = int("9223372036854775808")\n' > /tmp/int_wrap.al && output/bin/al /tmp/int_wrap.al
# 修复后：ValueError: cannot convert string to int: '9223372036854775808'，rc=1
printf 'v = int("0xFFFFFFFFFFFFFFFF")\n' > /tmp/int_hex.al && output/bin/al /tmp/int_hex.al
# 修复后：ValueError，rc=1（hex 路径同族环绕一并消除）
```

## 修复

`int()` 的字符串转换（lang/c/vm/vm.cc 的 IntrinsicType_int）原先调用
`ParseInt64Literal`。该函数是为源码字面量设计的：`stoll` 抛 out_of_range 时回退到
`stoull`，按二进制补码重新解释（§2.1 的字面量环绕语义），于是 (2^63, 2^64] 的值静默环绕。
改为直接调用 `std::stoll`，它的 out_of_range 落入既有 catch，统一转成 `ValueError`（任何进制）
（vm.cc:11623-11634）。源码字面量路径（`ConvertConstType`，§2.1 环绕）与类型化输入
读取路径（`>:x`，独立错误消息）不受影响。

## 验证

- 越界四形态（MAX+1 / MIN-1 / 2^64 / hex 2^64-1）统一 ValueError，rc=1；
- 边界值 INT64_MAX / INT64_MIN、`int("0xFF")`、`int("0755")` 等正常解析不变；
- 守卫 `fuzz/test_int_str_int64_wrap.al` 双轮 PASS（RED→GREEN）；
- `--only fuzz,builtin,basic,error,math` 164 项用例跑 2 轮全绿（2 个 FAIL 来自 #159 与 #160 的
  RED 守卫，那两个问题尚未修复）。

## 下游影响

解析外部数值（配置、日志、数据交换）时，在 2^63 边界会拿到符号翻转的脏值并被静默
继续传播。同一函数两种越界行为也破坏了错误处理的一致预期：捕获 ValueError 的代码
在这种形态下捕获不到异常。
