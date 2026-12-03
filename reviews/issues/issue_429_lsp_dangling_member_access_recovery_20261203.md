# Issue #429: [lsp·中] 悬空成员访问的硬错误破坏 lsp 补全(编辑中的文档是常态)

- **分类**: lsp / parser 错误恢复
- **风险**: 中(用户正在输入 `this.`、`obj.` 的文档是编辑常态;解析硬错误恢复丢弃整条语句,包围 class/function 的行区间塌缩,`this.` 成员补全退化为全局列表)
- **日期**: 2026-12-03
- **状态**: resolved(2026-12-03 修复;修复提交随本票落库)

## 现象

`tests/lsp/test_lsp_completion.al` 断言 `return this.` 位置应补全包围类的属性 `prefix` 与方法 `greet`,实际返回全局符号列表(测试基线失败甄别结论:合入附带)。探针(`ALS_COMPLETION_DEBUG` 转储 decl walk)证实:

- fixture 中 `return this.`(第 13 行)语句被丢弃,greet fn body 为空,其行区间塌缩为 [12,12],class 行区间随之塌缩为 [10,12];
- `this.` 补全的成员选择器要求成员 scope 包含补全行(13),13 ∉ [10,12] → 成员为空 → 回退默认作用域;
- publishDiagnostics 携带 `expected identifier after '.'`。

## 根因

`411e24086` 将悬空成员访问(`obj.` 后无标识符)从静默接受改为 `ParseAttribute` 内的硬 FatalError(编译路径的正确契约:防止部分属性链被静默编译进缓存)。lsp 前端是唯一的 `SetErrorRecovery(true)` 调用方:`ParseStmts` 捕获 FrontendFatal 后按语句边界重同步,出错语句整条丢弃——对编译无害,对编辑器解析却是常态路径,丢语句顺带摧毁包围声明的行区间。

## 修复方案

`ParseAttribute` 在 `errorRecovery_` 模式下不再 FatalError:记录 `expected identifier after '.'` 非致命诊断(与编译路径同文案),返回未变更的 entity 并让下一个 token 开启下一条语句。语句保持可解析,包围 class/function 行区间完整;编译路径(recovery 关闭)行为不变。诊断仍会出现在 publishDiagnostics,用户输入错误依旧可见。

## 守卫

`tests/lsp/test_lsp_completion.al` 的 `this.` 断言即守卫(修复前红:返回全局列表;修复后绿:成员 [prefix, greet] 按排序交付)。回归:`--fresh --only lsp,parser,lexer` 106 例 × 3 轮全绿;`--fresh --test lsp/test_lsp_completion.al` 3 轮全绿。

## 复现命令

```bash
# 修复前:成员补全退化为全局列表
output/bin/al tests/lsp/test_lsp_completion.al
# [AL3001] tests/lsp/test_lsp_completion.al:152:8: AssertionError: this.attrs offered, got: [kMax, result, ...]
```
