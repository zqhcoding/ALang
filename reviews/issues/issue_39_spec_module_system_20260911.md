# Issue #39: SPEC 模块体系：路径导入回退描述失实、`;` 分隔符缺记载、shebang 自相矛盾、参数注解仅语法

- **分类**：SPEC 一致性（§12.1/§12.2/§17）
- **风险等级**：中低
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §E

## 现象（均在基线 `78cdcb41` 源码核对/实测）

### 1. §12.1.13 路径导入"不回退"为假
SPEC（4930 行区段 @审计时）："路径导入（如 `import utils/math`）只在与导入文件相对的路径中搜索，不会回退到入口目录或标准库路径"。实现：`lang/c/parser/module_loader.cc` 的 `FindAlModuleFile` 对含 `/` 的模块名同样先试 `currentDir/<name>.al` 再遍历 `importPaths_`（入口目录为 `importPaths_[0]`），无任何路径导入特判。实测：入口目录下的 `lib/helper.al` 从嵌套模块内 `import lib/helper` 成功加载（SPEC 声称应失败）。

### 2. §12.2 未记载模块初始化器的 `;` 分隔符
§16.8（11754/11762 行区段）明确"`;` 可在模块初始化器括号内作可选参数分隔（与 `,` 等价）"并引用 §12.2；实现同时接受 `,` 与 `;`（`lang/c/parser/parser.cc` 模块初始化器参数分隔分支）。但 §12.2 通篇只用 `,`，从未提及 `;`——交叉引用落空。

### 3. §17.3 shebang 段自相矛盾
同段先称"`#!al` **仅在文件第一行**被识别为 shebang 并跳过"，又称"**不支持** `#!/usr/bin/env al` 等 Unix 风格 shebang（词法分析器仅匹配 `#!` 前缀，但 `al` 之后的路径部分会被当作注释内容跳过）"。实现：任何 `#` 开头行即注释（`lang/c/lexer/comment.h`，无 `#!al` 特判、无首行判定），故 `#!/usr/bin/env al` 首行整体被跳过、脚本正常执行；"仅第一行识别"不成立。限制仅来自内核 exec，而非词法器。

### 4. §17.4 参数类型注解"解析即丢弃"未注明
§17.4（11850 行区段）列出"参数类型注解 `function foo(a : int)`"。实现：形参注解经 `ParseTypeAnnotation()` 解析后 `(void)` 丢弃（`lang/c/parser/parser.cc:1163` 区段），无编译校验亦无运行时检查——与返回类型注解（运行时检查）和变量注解（编译期校验）形成未声明的落差，易被误读为已实施类型检查。§16.8 的 `:` 用途清单也未列此行。

### 5. 结构性小问题
- §23 版本信息标准库清单漏 `path` 模块（13922 行区段 @审计时；`modules/path/` 存在且 §12.3.7 整节文档化）。
- §12.3.0 同步清单用旧名 `fs.rmDir`（实际注册名 `removeDir`，`rmDir` 会 ImportError）。
- §12.3.0 返回值例外清单把 `tcpRecv`（数据接收函数）归入"协程状态查询类"，分类名实不符。

## 复现

```bash
# 路径导入回退：入口目录布局 entry/{main.al, lib/helper.al, nested/inner.al}
# inner.al: import lib/helper   → 成功（SPEC 称不会回退入口目录）
./output/bin/al -c '<: path.join("a", "b")' 2>/dev/null || true   # path 模块存在（§23 清单漏记）
```

## 修复方案建议（供开发者合入）

1. §12.1.13 改写："路径导入先按当前文件相对路径搜索，未命中后与其他导入一样回退 importPaths_（含入口目录）"。
2. §12.2 补 `;` 等价分隔符说明。
3. §17.3 改写："任何 `#` 行注释即覆盖 shebang 行；`#!/usr/bin/env al` 同样被当注释跳过（限制仅来自内核 exec）"。
4. §17.4/§16.8 注明"参数注解当前仅接受语法、不做检查"。
5. §23 清单补 `path`；`rmDir` 改 `removeDir`；tcpRecv 分类改"对端关闭语义类"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`
