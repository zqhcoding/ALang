# Issue #22: 混合列表的通配推断匹配一切注解参数——`list[int]` 拦不住 `[1, "a"]`

- **分类**：编译期类型校验深度（§18.4 / §18.5）
- **风险等级**：中（元素校验在最需要它的异构数据场景失效）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 蓝军验收通过，见 tofix_issue_22_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

```
l : list[int] = [1, "a"]     # 编译通过，exit 0——注解零拦截
l : list[int] = [1, 2, 3]    # 通过（正确）
l : list[int] = ["a"]        # 编译错误（正确）：expected 'list[int]' but inferred 'list[str]'
```

混合列表 `[1, "a"]` 被推断为「通配元素」（`list[*]` 语义），而**通配推断参数与任何注解参数都兼容**——注解越到异构数据越失效。

## 复现测试用例

- `tests/type_annot/test_mixed_list_wildcard.al`（+`.expected`）— **当前预期失败（RED 守卫）**：期望 `EXIT_CODE=1` + `type mismatch for variable`；当前 exit 0。
- 反向正向面（修复后仍须通过，落 T9 正向矩阵）：`l : list[*] = [1, "a"]` 保持合法。

## SPEC 引用

- §18.5：`x : list[str] = [1, 2, 3]` → COMPILE ERROR——SPEC 的意图是**元素逐一校验**；混合列表恰恰是元素校验最该拦截的输入。
- §18.4：`list[*]` 是**注解侧**的显式通配（用户声明接受任意元素），与**推断侧**的混合通配是两回事——当前实现把两者混为一谈。

## 源码证据

1. `lang/c/compiler/compiler.cc:514-526`（InferTypeFromExpr List 分支）：元素不全同型 → `params` 清空并压入单一 Wildcard。
2. `lang/c/compiler/compiler.cc:394-396`（matches）：`if (kind == Wildcard) { return true; }`——推断侧通配无条件放行，不检查注解参数是否为 `*`。

## 危害

- 异构数据（解析结果、混合配置等）贴上 `list[int]` 标签后，下游按 int 使用的代码全部失去编译期保护——与同族问题 #17/#18/#23 合起来看，参数化校验的实际覆盖远低于 SPEC 表面承诺。

## 修复方案建议（供开发者合入）

1. `matches()` 容器参数块：推断侧 Wildcard 参数仅当 `annotation.paramTypes[i] == "*"`（即注解侧也是通配）时放行；否则按不匹配处理。
2. 语义表述（供 SPEC §18.5 措辞参考）：「混合元素列表推断为通配；通配推断仅与 `list[*]` 形式注解兼容」。
3. 验收标准：守卫转正；`list[*]` 接受混合、`list[int]` 接受同型 int、空列表放行三项正向保持；全套件无回归。

## 关联

- 阶段 4 定案 B；同族 #17（注解口子）、#18（set 元素）、#23（dict 键值）
