#275 — [parser/类·中] 类体属性空初始化器被静默接受：`class A { x = }` 编译通过且属性被静默丢弃（模块级同样写法会报错，类体不报）

- **分类**: 词法/解析（类体属性声明 × 赋值语句空 RHS）。静默误收类缺陷，既有缺陷，非本批引入
- **风险**: 中。畸形类体静默编译通过（rc=0，无任何诊断），属性从 ClassInfo/attrNames 中
  彻底消失。运行期用户只会看到 `AttributeError: object has no attribute 'x'`，诊断位置远离
  出问题的源文本。这违反诊断基线：语法错误必须报错，静默丢弃与 #166、#122 属同族误收缺陷
- **日期**: 2026-11-07（审计方对一组 malformed-source（畸形源文本）用例审计时发现）
- **状态**: resolved（2026-11-11 审计方验收通过）。提交 `21f1ddc1` 后，空 RHS 在三种形态下统一
  报硬错误。守卫用例通过，且四种保留的诊断形态实测无回退，见 tofix_issue_275_resolved.md

## 观测行为（实测，macOS arm64 release）

| 输入 | 期望 | 实测 |
|---|---|---|
| `class A { x = }` | 编译报错（空 RHS） | rc=0 静默通过，`A()` 构造成功、实例无 `x` 属性 |
| `class A { x = \n}`（换行后才写右花括号） | 编译报错 | rc=0 静默通过，属性同样消失 |
| `x = }`（模块级同样写法） | 编译报错 | rc=1 `can not handle token: [Separator: }]`（正确） |
| `class A { y = 5 }` | 通过 | rc=0（对照正常） |

`class A { x = }` + `a = A()` + `a.x` → 运行期 `AttributeError: object has no
attribute 'x'`（诊断位置远离畸形源文本）；`type(a.x).name` 不可达。

## 源码证据

- 类体语句流经 `ParseStmts`（`lang/c/parser/parser.cc`）：赋值语句 RHS 的
  `ParseExpr` 失败返回 null 时，语句仍以非 null 形态进入列表，且无任何诊断。
  `lang/c/compiler/stmt_class.cc` 的 classAttrs 收集会跳过初始化器为 null 的属性，
  `attrNames` 因此不含 `x`；`expr_call.cc` 的「initializer must provide value」
  检查也就不会触发，因为它只检查已注册的属性；
- 模块级同样写法走 `ParseModule` 的 fatal 路径并报错。类体与模块级的行为分叉；
- 基线对照：`1f625c78`（2026-10-24，本窗口起点）的工作树构建后，同样写法同样静默，
  因此不是 41a9dcb4/19c13e38 批次引入（41a9dcb4 的错误恢复路径受 `errorRecovery_`
  门控，CLI 场景下该开关关闭）。

## 复现测试用例

- `tests/class/test_class_attr_empty_initializer_reject.al`（RED，即当前失败用例）：
  期望终态由 `// EXIT_CODE=1` 固定。当前 rc=0 静默通过，套件判 FAIL，修复后转为通过

```
output/bin/al tests/class/test_class_attr_empty_initializer_reject.al
# 修复前：rc=0（静默）；期望：编译期拒绝 + 引导诊断指认空 RHS（含换行收尾形）
```

## 处置方向

类体属性声明路径应对空 RHS 显式报错，指认 `=` 后缺少表达式，覆盖换行后才写右花括号的
形态；以模块级 fatal 行为作为对照基线。守卫用例转为通过，本单即完成。
