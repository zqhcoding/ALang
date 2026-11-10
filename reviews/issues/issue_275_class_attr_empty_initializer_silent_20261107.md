#275 — [parser/类·中] 类体属性空初始化器静默接受：`class A { x = }` 编译通过且属性被静默丢弃（模块级同形报错，类体不报）

- **分类**: 词法/解析（类体属性声明 × 赋值语句空 RHS）——静默误收（既有缺陷，非本批引入）
- **风险**: 中：畸形类体静默编译通过（rc=0 零诊断），属性从 ClassInfo/attrNames 中彻底消失 → 运行期远离现场的 `AttributeError: object has no attribute 'x'`；违反诊断基线（语法错误必须报错，静默丢弃 = 误收家族 #166/#122 同族）
- **日期**: 2026-11-07（蓝军 malformed-source 电池审计发现）
- **状态**: **resolved（2026-11-11 蓝军验收通过）**——`21f1ddc1` 提交后空 RHS 硬错误三形态统一；守卫转绿 + 四保留诊断形态实测不回退，见 tofix_issue_275_resolved.md

## 观测行为（实测，macOS arm64 release）

| 输入 | 期望 | 实测 |
|---|---|---|
| `class A { x = }` | 编译报错（空 RHS） | **rc=0 静默通过**，`A()` 构造成功、实例无 `x` 属性 |
| `class A { x = \n}`（换行后收口） | 编译报错 | **rc=0 静默通过**，属性同样消失 |
| `x = }`（模块级同形） | 编译报错 | rc=1 `can not handle token: [Separator: }]`（正确） |
| `class A { y = 5 }` | 通过 | rc=0（对照正常） |

`class A { x = }` + `a = A()` + `a.x` → 运行期 `AttributeError: object has no
attribute 'x'`（诊断位置远离畸形源）；`type(a.x).name` 不可达。

## 源码证据

- 类体语句流经 `ParseStmts`（`lang/c/parser/parser.cc`）→ 赋值语句 RHS
  `ParseExpr` 失败返回 null → 语句仍以非 null 形态入列（无诊断）→
  `lang/c/compiler/stmt_class.cc` 的 classAttrs 收集跳过 null 初始化器属性，
  `attrNames` 不含 `x`（`expr_call.cc` 的「initializer must provide value」
  检查因此不触发——它只查已注册属性）；
- 模块级同形走 `ParseModule` 的 fatal 路径报错——类体与模块级行为分叉；
- 基线对照：`1f625c78`（2026-10-24，窗口起点）工作树构建后同形同样静默 →
  非 41a9dcb4/19c13e38 批次引入（41a9dcb4 恢复路径有 `errorRecovery_` 门控，
  CLI 关闭）。

## 复现测试用例

- `tests/class/test_class_attr_empty_initializer_reject.al`（**RED**：期望终态
  钉 `// EXIT_CODE=1`，当前 rc=0 静默 → 套件判 FAIL，修复后转绿）

```
output/bin/al tests/class/test_class_attr_empty_initializer_reject.al
# 修复前：rc=0（静默）；期望：编译期拒绝 + 引导诊断指认空 RHS（含换行收口形）
```

## 处置方向

类体属性声明路径对空 RHS 显式报错（指认 `=` 后缺表达式，含换行收口形）；
模块级 fatal 行为为对照基线。守卫转绿即闭环。
