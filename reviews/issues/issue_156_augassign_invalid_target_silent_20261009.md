# Issue #156: [compiler/中高] `1 += 2` / `f() += 1` 静默丢弃：AugAssign 目标白名单外无 else 拒绝

- **分类**: 编译器静默接受非法代码（AugAssign 目标合法性 × 静默丢弃语句）
- **风险**: **中-高**。副作用已经发生，store 被丢弃：`f() += 1` 的 f 已经执行，增量凭空消失。
  与已修复的 #64（下标目标落空）同根，但目标形态是「根本不合法」而非「漏分支」
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 审计方验收通过（守卫 ×2 轮 + 白名单边界探针：嵌套下标/属性/call 属性全通过，`1 += 2` 编译错误）；SPEC §4.6.2 同步）

## 现象

对不可赋值目标使用复合赋值，编译运行双成功、计算结果静默丢弃：

| 语句 | 修复前 | 修复后 |
|---|---|---|
| `1 += 2` | rc=0，无警告（字面量目标） | 编译错误（带位置） |
| `f() += 1`（f 已定义） | rc=0：f 被调用、返回值与增量一起消失 | 编译错误（带位置） |
| `"s" += "t"` | rc=0，静默丢弃 | 编译错误（带位置） |
| 对照：`1 = 2` | 正确报错（普通赋值有目标检查） | 不变 |
| 对照：`a[0] += 5` | #64 修复后正常工作 | 不变 |

## 根因方向

`CompileAugAssign`（lang/c/compiler/compiler.cc:1850-2005）对 target 仅处理
Name/Attribute/Subscript 三类，链尾**无 else 分支**：其他形态既不报错也不返回 false，
函数尾照常 `return true`。且 load 目标 + binop 指令已在前序发射（这就是 `f() += 1`
里 f 实际执行的原因），只有 store 被丢弃。修复：链尾加 else 分支报
"invalid augmented-assignment target" 编译错误（与普通赋值 `1 = 2` 的拒绝对齐）。

## 期望

编译错误。三个先例均已有结论拒绝：(a) 普通赋值 `1 = 2` 报错；(b) #64 把「合法目标
漏编译」定性为缺陷修复；(c) 切片赋值拒绝走带位置诊断（#71 (a)）。本单是同一
「非法目标必须显式拒绝」原则在 AugAssign 白名单外的缺口。

## 复现测试用例

`tests/fuzz/test_augassign_invalid_target_silent.al`（GREEN 守卫：`.expected`
断言「invalid augmented-assignment target 编译错误 + exit 1」，`--only fuzz` PASS）。

## 复现

```bash
printf '1 += 2\nprint("survived")\n' > /tmp/aug_lit.al && output/bin/al /tmp/aug_lit.al
# 修复后：invalid augmented-assignment target，rc=1

printf 'function f() { print("f called") return 1 }\nf() += 1\n' > /tmp/aug_call.al && output/bin/al /tmp/aug_call.al
# 修复后：invalid augmented-assignment target，rc=1（编译中止，f 的副作用不再发生）
```

## 修复

`CompileAugAssign` 的 Name/Attribute/Subscript 链尾补 else 分支：`ReportError` +
`exit(EXIT_FAILURE)`，报带行号/列位置的 `invalid augmented-assignment target`
（compiler.cc:2031-2041）。合法目标（Name / 属性链 / 下标，含类属性 extern 路径）
行为不变。

## 验证

- 三个非法形态（`1 += 2` / `f() += 1` / `"s" += "t"`）均 rc=1 带位置报错；
- 合法目标回归：`x += 5`、`c.n += 2`、`a[0] += 5` 输出 15/3/6 不变；
- 守卫 `fuzz/test_augassign_invalid_target_silent.al` 双轮 PASS；
- `--only fuzz,lexer,parser,class,functions,error` 234×2 全绿（其余 4 个 FAIL 为
  #157-#160 的 RED 守卫，对应问题尚未修复）。

## 下游影响

拼写错误（如想写 `x += 2` 写成 `f() += 2`）产生半执行状态：副作用发生、状态未更新，
排查困难；fuzzer 每命中该形态即得 rc=0 假绿。
