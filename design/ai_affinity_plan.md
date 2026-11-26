# AI 亲和演进计划（Vibe Coding 正典化路线）

日期：2026-11-18。状态：方向已经定案。本文档是特性清单与方案骨架，实施时逐项展开为详细设计并做提交切分。

目标：让 ALang 成为对 AI 结对编程（vibe coding）摩擦最小的语言：AI 把熟悉语言的写法迁移成 ALang 代码的正确率更高；编辑-运行-报错-修复回路的信号密度高；工具链可以被 agent 直接消费。姊妹文档：`design/ai_safety_plan.md`（执行管控，与本计划相互引用）。

---

## 0. 定案决策

| 决策 | 内容 |
|---|---|
| D1 常见误写对策：正典化优先 | 不把 AI 高频误写归并进语法、做成新别名（不新增 `in` 分隔符、不引入 `=>`/`lambda`）；把每个误写点做成引导性错误，正典形式由文档、formatter、lint 三层共同引导。低风险的一类误写（如 set 迭代）按既有 SPEC 承诺以错误消息教学（教 `.toList()`），不扩语法 |
| D2 命名约定：维持用户函数 PascalCase | 与内置 API camelCase 的双层约定不变；拼写差异由引导性错误提供保底处理，不放宽到 camelCase/snake_case |
| D3 既有别名 | `function/func/def/method`、`put/insert`、`push/append`、`contains/has`、`dumps/loads` 等既有别名不废弃（对存量代码与外来写法有兼容价值），但不再新增任何别名；文档与 lint 引导正典形式 |
| D4 文档归属 | 本计划管“反馈回路与正典化”；执行管控（能力门控/配额）归 `design/ai_safety_plan.md`；两个计划的 `al run --json` 输出契约合并为一处定义 |

## 1. 现状盘点

### 1.1 已有 AI 亲和资产（保持并强化）

| 资产 | 位置 |
|---|---|
| 引导性错误（错误消息本身即教学）：`'to_string' is incorrect, use 'toString'` 等 | `lang/c/vm/core/builtin/string_methods.cc:153`、`lang/c/compiler/types.cc`、全局 `open` 占位 `lang/c/compiler/compiler.cc:375` |
| 统一诊断形状 `file:line:col: 类名: 消息` + 源码行 + 显示宽度 caret | `lang/common/common.h:161`（ReportError），SPEC §8.2.1，`tests/error/` 有固定输出格式的回归测试 |
| 机器可读 API：`als --gen-stubs` 产出 modules/stdlib/intrinsics/builtins 四张 JSON | `lang/lsp/main.cc:79`、`lang/lsp/gen_stubs.cc` |
| JSON 诊断出口：`als --check [--semantic]` | `lang/lsp/main.cc:72` 附近 |
| Python 风格亲和：异常类名全套（`lang/c/vm/exceptions.h:379` ExceptionHierarchy 单表）、内建函数名、切片、f-string、解构 | SPEC §8.3/§15/§23 |
| 通过别名容忍兼容误写：`def/func` 等价关键字 | SPEC §23.1 |
| 快反馈回路：裸跑毫秒级、`--test` 单跑、`.alc` 内容哈希四重失效、JIT 默认开 | SPEC §21.7 |
| 双模式阻塞 I/O：同步写法在协程中自动挂起 | SPEC §14.7/§16.1 |
| 官方 LSP：hover 推断类型、inlayHint、自动补注解 codeAction | SPEC §26、`lang/lsp/` |

### 1.2 常见误写清单（正典化处理方式）

| 常见误写（来自其他语言的写法） | 现状 | 正典化处理（D1） |
|---|---|---|
| `for x in arr` | 冒号分隔（`for x : arr`，SPEC §5.2.2）；`in` 是合法标识符，写 `in` 时的解析行为不会给出教学提示 | 引导性解析错误：`use ':' as the for-in separator (for x : arr)`，caret 指向 `in` |
| `__init__` / `constructor` 方法 | 语言无构造方法（SPEC §7.2）；定义为同名方法是编译错误，但消息不会介绍初始化器模型 | 强化消息：`ALang has no constructors; use attribute initializers and Point(name=...) initializer calls (spec 7.2)` |
| `lambda x: x*2` / `(x) => x*2` | 两者都解析失败，只报不带引导的语法错误 | 引导性解析错误：`anonymous functions use 'function(v) { ... }' (spec 6.x)` |
| `None` / `null` / `undefined` | 不存在，`void` 兼任三角色（SPEC §23.3） | 引导性错误：`'null' is not defined -- ALang uses 'void' for the absence of a value` |
| `echo` / `console.log` / `<<` 输出 | 只有 `<:` 与 `print`（SPEC §23.3.6） | 引导性错误：`use 'print(x)' or '<: x' for output` |
| `go f()` / `async f()` / `await` | 只有 `co`（SPEC §14.1） | 引导性错误：`use 'co f()' to spawn a coroutine` |
| `x == null`、`try/catch (e)`、`except` | catch 变量无括号（SPEC §8.1） | 引导性解析错误示例：`catch variables are written without parentheses: 'catch e {'` |
| set 直接 for-in | 现抛 TypeError（SPEC §11.x） | 消息改为教学式提示：`sets are not iterable -- call s.toList() first` |
| 用户函数 snake_case/camelCase | 推荐但不强制（D2 维持） | lint 警告（P1 §4.4）：引导至 PascalCase；不加编译错误 |

### 1.3 反馈回路缺口（P0/P1 处理）

| 缺口 | 现状证据 |
|---|---|
| 未捕获异常无 ALang 层调用栈，只有抛出点一帧 | 栈逐帧 dump 的技术已存在于看门狗通道（`lang/c/vm/sysmon.cc` 的协程栈转储），但没有接入异常渲染 |
| 直接调用 arity 错误快速路径丢行号 | `lang/c/vm/core/ops/call.cc:1954`、`call.cc:2638` 分支报 `missing required argument` 无 `file:line`；协程 spawn 路径反而完整 |
| CLI 首错即停 | `als --check` 已支持语句级恢复多诊断，`al` 直跑只报第一条 |
| 无通用拼写建议 | 引导表外的拼错只有裸 `unknown string method 'x'` |
| 无错误码 | tooling 只能文本匹配，消息措辞一变就破坏解析 |
| 无 lint | 重复函数定义静默覆盖、unused/shadowing 无提示 |
| 错误输出走 stdout | SPEC §8.2.1 明文规定与普通输出共享流，agent 管道解析需要特判 |
| REPL 无多行续行 | `repl/repl_core/core.al` 逐行 eval，未完成的输入直接报语法错误 |

### 1.4 类型系统承诺不完整

- 参数注解“解析即丢弃”（SPEC §3.3.4）：AI 写 `function Foo(a : int)` 以为有保障，实际到运行时才暴露类型错误
- 类名不能作为注解类型（SPEC §3.3.5）

## 2. P0 特性设计

### 2.1 未捕获异常附 ALang 调用栈回溯

- 语义：未捕获异常在顶层渲染（`lang/common/common.h:242` ReportException 路径）时，在现有首帧输出之后追加逐帧回溯 `[frame] 函数名 文件:行`，最深 32 帧，超出部分计数截断
- 实现：复用看门狗已有的协程栈遍历（帧结构解释已存在），在异常传播时按当前帧快照打印；默认开启，`AL_STACKTRACE=0` 关闭
- 输出形状纳入 SPEC §8.2.1，`tests/error/` 增加固定输出格式的回归测试；协程故障幂等重抛路径（SPEC §14.2.1）同步携带
- 注意：诊断仍走现有输出通道（stderr 迁移见 P2），栈回溯不改变异常对象的属性契约

### 2.2 直接调用 arity 错误行号修复

- 现状：`call.cc:1954`/`call.cc:2638` 两个快速 arity 分支拿到的 `GetCurrentLineno()` 为 0，输出退化为无位置信息
- 方案：快速路径从当前指令流取 `InstCall` 自带的 lineno/colStart/colLen（编译期已写进指令，协程 spawn 路径 `core/coro/` 已是此做法）
- 验收：`tests/error/` 新增直接调用缺参的回归测试，断言输出含 `file:line:col` + caret

### 2.3 通用 did-you-mean 拼写建议

- 范围：全部“名字未命中”路径——内建方法（`unknown string method`）、模块函数、未定义变量/属性、类型注解名
- 算法：Damerau-Levenshtein 距离 ≤ 2（长度 ≥ 4 的词）或前缀匹配，从既有符号表（编译器符号表 + `kCompilerIntrinsicNames` + 各模块注册表）取候选；命中时消息追加 `did you mean 'x'?`，与既有手工引导表共存（手工表优先）
- 位置：编译器与 LSP 共享同一实现（诊断同源原则），VM 侧方法查找路径单独接同一函数
- 验收：`tests/error/` 固定格式回归测试 + LSP 诊断 fixture

### 2.4 引导性错误补全（§1.2 表逐项）

- 全部是解析器/编译器/VM 查找失败路径的消息升级，不改动语法、不新增别名（D1）
- 每条消息给出正典写法与 SPEC 章节号；`tests/error/` 逐条配固定输出格式的回归测试
- 词法层注意：`None/null/undefined/lambda` 均为合法标识符，引导错误只在“未定义名”与“函数调用/声明位置”出现，不影响用户真用这些名字做变量

### 2.5 canonical style 速查表

- 产出：SPEC §24 新增“正典形式”小节 + 文档目录单页速查；等价写法族逐个指定正典形式与理由：

| 等价写法族 | 正典形式 | 非正典（合法，文档引导远离） |
|---|---|---|
| 函数定义 | `function` | `func/def/method` |
| 类定义 | `class` | `cls` |
| else-if | `else if` | `elif`（Python 高频，是否反置由实施期实测决定） |
| 逻辑非 | `!` | `not` |
| f-string | `%"..."` | `f"..."`、`%'...'` |
| 注释 | `#` | `//`、`''' '''` |
| dict 插入/查键 | `put` / `contains` | `insert` / `has` |
| 实例引用 | `this` | `self` |
| 字符串 trim | `trim()` | `strip()` |
| 输出 | `print`/`<:` 按场景二选一并写明 | — |
| json 序列化 | `json.stringify/parse` | `dumps/loads` |

- formatter（`lang/lsp/formatter.cc`）在 P1 增加正典化改写选项（默认只排版不改写，正典化改写需显式开启）

## 3. P1 特性设计

### 3.1 `al run --json` 结构化执行输出

```json
{ "ok": false, "exitCode": 1,
  "diagnostics": [ { "file": "a.al", "line": 3, "col": 9, "len": 5,
                     "severity": "error", "code": "AL1004",
                     "message": "...", "hint": "did you mean 'indexOf'?" } ],
  "stdout": "...", "stderr": "...", "durationMs": 12,
  "events": [ { "type": "budget_exceeded", "kind": "time" } ] }
```

- `diagnostics` 复用 `als --check` 的 JSON 形状并扩展 `code/hint`；`events` 字段与 `design/ai_safety_plan.md` 的配额/门控事件合并定义（事件词汇表由该文档 §7 定义）
- 诊断仍照常打到输出通道，`--json` 只是额外提供机器可读终态，避免破坏人读用法

### 3.2 LLM 上下文包（gen-stubs 扩展）

- `als --gen-stubs --llm --out <file>`：在现有四张 JSON 之外合成单文件文本包，面向注入 LLM 的 system prompt：
  - 语法正典速查（§2.5 表）+ 常见误写对照（§1.2 表自动生成）
  - 内建函数/类型/异常层次/模块 API 摘要（签名 + 异常表，从 gen-stubs 数据源 + SPEC §16 结构化注释提取）
  - 引导错误对照表（"写 X 会得到什么错误、正典是什么"）
- 数据源：`lang/lsp/gen_stubs.cc` 既有清单 + 新增的引导错误注册表（集中在 §2.4 实施时建立，避免字符串散落在各 `*_methods.cc`）

### 3.3 参数注解校验

- 去掉“解析即丢弃”（SPEC §3.3.4）：参数注解进入符号表并参与校验——调用点对字面量实参做编译期检查（与变量注解同源推断引擎），运行时对任意实参抛 `TypeError`（返回注解已有此语义）
- 类名注解（SPEC §3.3.5 缺口）同期支持：`function Greet(g : Greeter)`
- SPEC §3.3/§3.8 同步改写；`tests/SPEC/` 测试与实现同批提交；推断引擎的扩展与 `lang/lsp` hover 采用同源实现
- 兼容：既有代码中“仅文档性”的参数注解若与实参冲突，首次会产生新诊断——发布说明需标注这一点

### 3.4 lint 基线（`als --check --strict`）

- 规则集（全部可配置开关）：重复函数定义（现静默覆盖）、未使用局部变量、未使用 import、shadowing 提示（现状是语义设计允许，只做提示不判错）、snake_case/camelCase 用户标识符引导（D2）、`== void` 之外的空值比较拼写
- 输出走诊断通道（JSON 出口复用 §3.1 形状）；默认关，`--strict` 开；只做提示，不新增编译期硬错误（不破坏存量代码）

### 3.5 错误码体系

- 形状：消息前缀 `[AL1xxx]`，分段：1xxx 词法/语法、2xxx 编译语义、3xxx 运行时、4xxx 类型系统、5xxx 模块/导入、6xxx 工具（LSP/gen-stubs）
- 兼容：文本消息本身保持不变，只在前面追加前缀；`tests/error/` 固定格式的回归测试与错误码同步更新；`als --check` JSON 的 `code` 字段（§3.1）与这里同源
- 目的：给 agent/IDE 一个解析用的稳定契约，消息措辞演进不再破坏 tooling 解析

## 4. P2 开放项（方向记录，未定案）

1. 错误流迁移 stderr：SPEC §8.2.1 现明文规定走 stdout；迁移影响人读习惯与既有测试，需要兼容开关（`--stderr-diagnostics`）与过渡期
2. MCP server：把 als 诊断/hover/补全包装为 MCP 工具，接入 AI IDE 生态；依赖 §3.1/§3.2 稳定后评估
3. REPL 多行续行：`repl/REPL_IMPLEMENTATION_PLAN.md` 已有续行设计（REPL_CONTINUE_PROMPT），实现时同步修复 eval 错误双渲染与 `<:`/ReportError 输出顺序错乱
4. async/await 语法别名：正典化立场下的开放问题——若实测显示 `co` 的误写率持续偏高，再议是否归并进语法作为别名（D1 的例外通道，需要实测数据支撑）
5. 包管理：依赖清单（`al.toml` 类）与能力预扫描（safety 计划 §7.2）合并设计
6. formatter 独立 CLI：`al fmt` 直调 LSP formatter 内核，CI 可用

## 5. 验收与测试策略

- 每个引导错误配 `tests/error/` 固定格式回归测试（`.expected` + EXIT_CODE）；栈回溯配 `tests/error/` 多帧用例；did-you-mean 配编译器与 VM 两侧用例
- P1 的 `al run --json`/gen-stubs `--llm` 配 `tests/lsp/`（真实 stdio 拉起 als 的既有测试模式）
- 参数注解校验按 SPEC 测试纪律与 `tests/SPEC/` 同批提交；lint 配 `als --check --strict` 的独立 fixture
- 全部落地后跑 `bash tests/run.sh --only error,lsp` 聚焦类目；性能项（栈回溯默认开启）按基准纪律跑 `benchmark/run.sh --al-only --c-only` 并更新 `docs/agents/baselines.md`

## 6. 与 ai_safety_plan.md 的关系

- `al run --json` 的 `events` 词汇表、能力预扫描（依赖 LLM 上下文包的静态 import 图）、错误码对 `CapabilityError` 的编码分配——三项契约在 safety 计划中定义、由本计划引用
- 本计划的引导错误/诊断强化让 agent 自纠错更快；safety 计划让 agent 执行更可控。两者共同覆盖“AI 亲和”的完整范围
