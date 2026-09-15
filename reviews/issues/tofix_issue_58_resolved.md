# tofix Issue #58: 下标/属性表达式后可直接调用（arr[0]()、d["k"](21)）

- **红方修复**：2026-09-14
- **对应 issue**：`issue_58_subscript_call_parse_reject_20260913.md`（低，后缀调用链 × 下标）
- **状态**：tofix（待蓝军验收）

## 根因

ParseCallAndAttribute 的后缀循环按「Call → Subscript → Attribute」顺序消费，
且在**属性后缀未命中时立即返回**——`arr[0]` 消费完下标后，同一轮属性未命中即
退出循环，`(` 落入语句层兜底（`can not handle token: [Separator: (]`）。
括号绕行 `(arr[0])()` 可用而直接调用被拒，自相矛盾；函数一等值链路在解析层
断开（§6.3.3 链式调用、§6.2.1 函数值语义）。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/parser/parser.cc` | ① 后缀循环改为「三种后缀（Call/Subscript/Attribute）逐轮尝试，任一有进展则继续，全部无进展才返回」——下标/属性结果上的调用后缀得以解析（`arr[0]()`、`d["k"](21)`、`box["fns"][0]()`、`xs[0:2][1]()`）；② ParseCallArgs 新增**换行守卫**：`(` 若起始于前一个有效 token 的**下一行**，视为新语句的起始而非本表达式的实参组（语句按行分隔且词法器无行 token——否则 `assert(1==1)` 后跟括号表达式语句 `(4+4)` 会被吞接为调用；守卫同时修掉了直接调用形态下同族的既有吞接隐患，如 `f(a)` 换行 `(b)`） |

行为变化：同行的后缀链（调用/下标/属性任意顺序交错）全量可用；跨行 `(` 一律
归属新语句（与 Python 的行为一致）。链式调用 `f(a)(b)` 文档语义不变（同行）。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/functions/test_subscript_call.al` rc=0
   （`arr[0]() == 42`、`d["k"](21) == 42`）。
2. **正交探针**（rc=0）：`arr[0](5)`/`arr[1]()`、`d["k"](10,4)`、属性+下标+调用
   三级链 `box["fns"][0]()`、切片后下标后调用 `xs[0:2][1]()`、链式调用
   `Maker(3)(4)`、嵌套链 `Maker(Maker(1)(2))(0)`、`(arr[1])()` 括号形态、
   `s.upper().len` 属性链。
3. **吞接回归钉**：`assert(1 == 1)` 换行 `(4 + 4)` 保持两条语句（含无注释间隔的
   最小形态）；`tests/parser/test_expr_statement.al` 全过（该文件暴露了吞接回归）。
4. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。

## 验收后补充（2026-09-15，GCC Release 构建修复 `130dcd2f`）

阶段 5.5 GC 收口专项在 Linux 验证时发现：换行守卫的 `size_t prevMeaningfulLine` 与
`Token::lineStart`（int）比较触发 GCC `-Werror=sign-compare`，**Release 配置编不过**
（clang 与 Debug/ASan 配置均不告警，故 macOS 与 Linux ASan 验证皆未暴露）。修复为
int 对齐（commit `130dcd2f`），GCC Release 构建复验通过。
