# Issue #27: multi-assign 带注解目标的 mismatch 校验缺失（史前缺口，非 a286ee88 引入）

- **日期**: 2026-09-11
- **状态**: resolved（2026-09-11 蓝军验收通过，见 tofix_issue_27_resolved.md）
- **严重度**: 低
- **类别**: 编译期类型校验完整性（#19/#25 同域延伸）
- **发现途径**: #25 补修（a286ee88）验收探针

## 现象

multi-assign 语句中带类型注解的目标**完全不做 mismatch 校验**——flat 与嵌套均静默放行，
与单变量声明路径和「先声明后赋值」路径行为分叉：

```
a : int, b : str = ["x", "y"]      # rc=0 —— 'int' 目标收到 'str' 元素，无报错
a : list[list[int]], b : str = [["s"], "x"]   # rc=0 —— 嵌套 mismatch 同样放行

# 对照（均正确报 compile error）：
a : int = "x"                      # expected 'int' but inferred 'str'
a : int
a = "x"                            # 同上（声明后赋值路径有校验）
x : list[list[int]]
x = [["s"]]                        # 嵌套 mismatch 也能捕获
```

（multi-assign 语义为逐元素赋值：`a` 收到 `"x"`。）

## 根因

compiler.cc multi-assign 路径（`CompileMultiAssign` 元素 store 段，约 :1420-1455）：
a286ee88 已把注解**解析**替换为共享 `ResolveTypeAnnotation`（合法性 + bytes + 嵌套结构化
注解均已生效，`varTypes`/`varAnnotations` 也已注册），但元素 store 是直接 `AddInstruction`
发射（:1452），未走普通赋值路径的「推断 RHS 类型 vs varAnnotations 校验」分支——该分支
位于 CompileAssign/名字 store 共享代码，multi-assign 从未接入。

- 元素 RHS 是 `list[i]` 下标加载，编译期推断不出元素类型，编译期校验在此路线上天然受限；
  但**声明后赋值路径能捕获**说明运行时/编译期混合校验在普通 store 上是存在的，
  multi-assign store 绕过了它。
- 静态核实：a286ee88 diff 仅替换解析块（旧内联块同样零校验、同样直发 store 指令），
  store 发射未动——**修复前后行为一致，属史前缺口**，与 #25 本轮声明范围
  （合法性/bytes/嵌套）无交集。

## 复现

```bash
printf 'a : int, b : str = ["x", "y"]\n' > /tmp/r27.al
output/bin/al /tmp/r27.al          # 期望 compile error，实测 rc=0
output/bin/al /tmp/r27.al 2>&1; echo $?
```

## 期望

multi-assign 带注解目标的元素赋值与普通赋值同规则：
- 编译期可推断（如字面量元素）时报 mismatch；不可推断时回落运行时校验或至少文档化豁免。
- 修复后补守卫（flat + 嵌套 + 正向伴随），并核对 SPEC §13.4/§18 对 multi-assign
  注解语义的描述是否需要刷新。

## 附注

- #25（a286ee88）验收按声明范围通过，本缺口单独立单跟踪。
- 关联：reviews/issues/tofix_issue_25_resolved.md（本轮修复记录）、
  reviews/issues/issue_19、issue_25 域。
